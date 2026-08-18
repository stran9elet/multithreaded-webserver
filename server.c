/**
 * @file server.c
 * @brief Multithreaded HTTP Web Server in C using POSIX threads (pthreads).
 */

#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define DEFAULT_PORT 8080
#define BUFFER_SIZE 8192
#define BACKLOG 128

/* Shared server statistics protected by mutex */
typedef struct {
    unsigned long total_requests;
    int active_threads;
    time_t start_time;
    pthread_mutex_t lock;
} server_stats_t;

/* Context passed to each worker thread */
typedef struct {
    int client_fd;
    struct sockaddr_in client_addr;
    server_stats_t *stats;
} client_context_t;

/* Global server socket for signal cleanup */
static int g_server_fd = -1;
static volatile sig_atomic_t g_running = 1;

void handle_sigint(int sig) {
    (void)sig;
    g_running = 0;
    if (g_server_fd != -1) {
        close(g_server_fd);
        g_server_fd = -1;
    }
}

/**
 * Sends a formatted HTTP response to the client socket.
 */
static void send_response(int client_fd, int status_code, const char *status_text,
                          const char *content_type, const char *body) {
    char response_buf[BUFFER_SIZE];
    size_t body_len = body ? strlen(body) : 0;

    int total_len = snprintf(response_buf, sizeof(response_buf),
        "HTTP/1.1 %d %s\r\n"
        "Server: C-Pthread-Server/1.0\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s",
        status_code, status_text, content_type, body_len, body ? body : "");

    if (total_len > 0) {
        ssize_t sent = 0;
        size_t to_send = (size_t)total_len;
        while (sent < (ssize_t)to_send) {
            ssize_t n = send(client_fd, response_buf + sent, to_send - sent, 0);
            if (n <= 0) break;
            sent += n;
        }
    }
}

/**
 * Parses and processes a single HTTP request, routing to appropriate endpoint.
 */
static void process_request(int client_fd, const char *request, const char *client_ip,
                            server_stats_t *stats) {
    char method[16] = {0};
    char path[256] = {0};
    char protocol[16] = {0};

    if (sscanf(request, "%15s %255s %15s", method, path, protocol) < 2) {
        send_response(client_fd, 400, "Bad Request", "text/plain", "400 Bad Request\n");
        return;
    }

    printf("[Worker %lu] %s %s from %s\n", (unsigned long)pthread_self(), method, path, client_ip);

    /* Route handling */
    if (strcmp(method, "GET") == 0) {
        if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
            const char *html =
                "<!DOCTYPE html>\n"
                "<html>\n"
                "<head><title>C Multithreaded Web Server</title></head>\n"
                "<body style=\"font-family: sans-serif; max-width: 600px; margin: 40px auto; padding: 20px; line-height: 1.6;\">\n"
                "  <h1 style=\"color: #2b6cb0;\">&#9881; Multithreaded C Server</h1>\n"
                "  <p>Hello from a lightweight HTTP server powered by <strong>POSIX pthreads</strong> in C!</p>\n"
                "  <ul>\n"
                "    <li><a href=\"/stats\">/stats</a> - View server stats (JSON)</li>\n"
                "    <li><a href=\"/hello\">/hello</a> - Simple greeting endpoint</li>\n"
                "  </ul>\n"
                "</body>\n"
                "</html>\n";
            send_response(client_fd, 200, "OK", "text/html; charset=UTF-8", html);
        }
        else if (strcmp(path, "/stats") == 0) {
            char json[512];
            pthread_mutex_lock(&stats->lock);
            unsigned long total = stats->total_requests;
            int active = stats->active_threads;
            long uptime = (long)(time(NULL) - stats->start_time);
            pthread_mutex_unlock(&stats->lock);

            snprintf(json, sizeof(json),
                "{\n"
                "  \"server\": \"C-Pthread-Web-Server\",\n"
                "  \"uptime_seconds\": %ld,\n"
                "  \"total_requests\": %lu,\n"
                "  \"active_threads\": %d\n"
                "}\n",
                uptime, total, active);
            send_response(client_fd, 200, "OK", "application/json", json);
        }
        else if (strcmp(path, "/hello") == 0) {
            const char *msg = "Hello, World! Greetings from the C pthread server!\n";
            send_response(client_fd, 200, "OK", "text/plain; charset=UTF-8", msg);
        }
        else {
            const char *not_found = "404 Not Found: The requested resource does not exist.\n";
            send_response(client_fd, 404, "Not Found", "text/plain", not_found);
        }
    }
    else if (strcmp(method, "POST") == 0 && strcmp(path, "/echo") == 0) {
        /* Find body in HTTP request after \r\n\r\n */
        const char *body_start = strstr(request, "\r\n\r\n");
        if (body_start) {
            body_start += 4;
            send_response(client_fd, 200, "OK", "text/plain", body_start);
        } else {
            send_response(client_fd, 200, "OK", "text/plain", "No payload found.\n");
        }
    }
    else {
        send_response(client_fd, 501, "Not Implemented", "text/plain", "501 Method Not Implemented\n");
    }
}

/**
 * Worker thread entry point. Handles communication with one client.
 */
static void *client_thread(void *arg) {
    client_context_t *ctx = (client_context_t *)arg;
    char buffer[BUFFER_SIZE];
    char client_ip[INET_ADDRSTRLEN];

    inet_ntop(AF_INET, &ctx->client_addr.sin_addr, client_ip, sizeof(client_ip));

    /* Update thread stats */
    pthread_mutex_lock(&ctx->stats->lock);
    ctx->stats->total_requests++;
    ctx->stats->active_threads++;
    pthread_mutex_unlock(&ctx->stats->lock);

    /* Read client HTTP request until end of headers */
    ssize_t total_read = 0;
    while (total_read < (ssize_t)sizeof(buffer) - 1) {
        ssize_t n = recv(ctx->client_fd, buffer + total_read, sizeof(buffer) - 1 - total_read, 0);
        if (n <= 0) break;
        total_read += n;
        buffer[total_read] = '\0';
        if (strstr(buffer, "\r\n\r\n") != NULL) {
            break;
        }
    }

    if (total_read > 0) {
        process_request(ctx->client_fd, buffer, client_ip, ctx->stats);
    }

    /* Clean up socket and update active threads */
    close(ctx->client_fd);

    pthread_mutex_lock(&ctx->stats->lock);
    ctx->stats->active_threads--;
    pthread_mutex_unlock(&ctx->stats->lock);

    free(ctx);
    return NULL;
}

int main(int argc, char *argv[]) {
    int port = DEFAULT_PORT;
    if (argc > 1) {
        port = atoi(argv[1]);
        if (port <= 0 || port > 65535) {
            fprintf(stderr, "Error: Invalid port number %s\n", argv[1]);
            return EXIT_FAILURE;
        }
    }

    /* Register signal handler for graceful shutdown */
    signal(SIGINT, handle_sigint);
    signal(SIGTERM, handle_sigint);
    signal(SIGPIPE, SIG_IGN); /* Avoid crash if client disconnects abruptly */

    /* Initialize server stats */
    server_stats_t stats;
    stats.total_requests = 0;
    stats.active_threads = 0;
    stats.start_time = time(NULL);
    if (pthread_mutex_init(&stats.lock, NULL) != 0) {
        perror("Failed to initialize stats mutex");
        return EXIT_FAILURE;
    }

    /* Create TCP listener socket */
    g_server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_server_fd < 0) {
        perror("socket creation failed");
        return EXIT_FAILURE;
    }

    /* Allow instant port reuse */
    int opt = 1;
    setsockopt(g_server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    /* Bind to 0.0.0.0:<port> */
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(port);

    if (bind(g_server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("bind failed");
        close(g_server_fd);
        return EXIT_FAILURE;
    }

    if (listen(g_server_fd, BACKLOG) < 0) {
        perror("listen failed");
        close(g_server_fd);
        return EXIT_FAILURE;
    }

    printf("====================================================\n");
    printf(" Multithreaded Web Server running on port %d\n", port);
    printf(" Open in browser: http://localhost:%d\n", port);
    printf(" Press Ctrl+C to stop.\n");
    printf("====================================================\n");

    /* Accept connection loop */
    while (g_running) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);

        int client_fd = accept(g_server_fd, (struct sockaddr *)&client_addr, &addr_len);
        if (client_fd < 0) {
            if (!g_running) break; /* Interrupted by signal */
            if (errno == EINTR) continue;
            perror("accept error");
            continue;
        }

        /* Allocate thread context */
        client_context_t *ctx = malloc(sizeof(client_context_t));
        if (!ctx) {
            perror("malloc failed");
            close(client_fd);
            continue;
        }
        ctx->client_fd = client_fd;
        ctx->client_addr = client_addr;
        ctx->stats = &stats;

        /* Spawn worker pthread for the client */
        pthread_t tid;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

        if (pthread_create(&tid, &attr, client_thread, ctx) != 0) {
            perror("pthread_create failed");
            close(client_fd);
            free(ctx);
        }
        pthread_attr_destroy(&attr);
    }

    printf("\nServer shutting down...\n");
    pthread_mutex_lock(&stats.lock);
    printf("Final Summary: Processed %lu total requests.\n", stats.total_requests);
    pthread_mutex_unlock(&stats.lock);

    pthread_mutex_destroy(&stats.lock);
    return EXIT_SUCCESS;
}
