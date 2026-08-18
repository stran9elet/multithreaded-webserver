/**
 * @file client.c
 * @brief Multithreaded HTTP Web Client / Benchmark tool in C using pthreads.
 */

#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/time.h>

#define BUFFER_SIZE 8192

/* Shared client statistics */
typedef struct {
    unsigned long total_requests;
    unsigned long success_count;
    unsigned long error_count;
    double total_latency_ms;
    double min_latency_ms;
    double max_latency_ms;
    pthread_mutex_t lock;
} client_stats_t;

/* Arguments passed to each worker thread */
typedef struct {
    int thread_id;
    const char *host;
    int port;
    const char *path;
    int requests_per_thread;
    client_stats_t *stats;
} worker_arg_t;

/**
 * Calculates time difference in milliseconds.
 */
static double get_elapsed_ms(struct timeval start, struct timeval end) {
    return (double)(end.tv_sec - start.tv_sec) * 1000.0 +
           (double)(end.tv_usec - start.tv_usec) / 1000.0;
}

/**
 * Sends a single HTTP GET request and receives the response.
 */
static int send_http_request(const char *host, int port, const char *path, char *resp_sample, size_t sample_size) {
    struct hostent *server = gethostbyname(host);
    if (!server || !server->h_addr_list[0]) {
        return -1;
    }

    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    memcpy(&serv_addr.sin_addr.s_addr, server->h_addr_list[0], (size_t)server->h_length);
    serv_addr.sin_port = htons(port);

    int sock = -1;
    int retries = 3;
    while (retries-- > 0) {
        sock = socket(AF_INET, SOCK_STREAM, 0);
        if (sock < 0) return -1;

        if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) == 0) {
            break; /* Connected successfully */
        }
        close(sock);
        sock = -1;
        usleep(2000); /* 2ms backoff before retry */
    }

    if (sock < 0) return -1;

    /* Build HTTP GET request */
    char request[512];
    int req_len = snprintf(request, sizeof(request),
        "GET %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "User-Agent: C-Pthread-Client/1.0\r\n"
        "Connection: close\r\n"
        "\r\n",
        path, host, port);

    if (send(sock, request, (size_t)req_len, 0) < 0) {
        close(sock);
        return -1;
    }

    /* Read response completely */
    char buffer[BUFFER_SIZE];
    ssize_t total_bytes = 0;
    while (total_bytes < (ssize_t)sizeof(buffer) - 1) {
        ssize_t n = recv(sock, buffer + total_bytes, sizeof(buffer) - 1 - total_bytes, 0);
        if (n <= 0) break;
        total_bytes += n;
    }
    close(sock);

    if (total_bytes <= 0) return -1;

    buffer[total_bytes] = '\0';
    if (resp_sample && sample_size > 0) {
        strncpy(resp_sample, buffer, sample_size - 1);
        resp_sample[sample_size - 1] = '\0';
    }

    /* Check for 200 OK */
    if (strstr(buffer, "200 OK") != NULL) {
        return 0;
    }
    return 1; /* Non-200 response */
}

/**
 * Worker thread sending multiple sequential HTTP requests.
 */
static void *worker_thread(void *arg) {
    worker_arg_t *warg = (worker_arg_t *)arg;

    for (int i = 0; i < warg->requests_per_thread; ++i) {
        struct timeval start, end;
        gettimeofday(&start, NULL);

        char sample[256] = {0};
        int status = send_http_request(warg->host, warg->port, warg->path,
                                       (i == 0 && warg->thread_id == 0) ? sample : NULL, sizeof(sample));

        gettimeofday(&end, NULL);
        double latency = get_elapsed_ms(start, end);

        pthread_mutex_lock(&warg->stats->lock);
        warg->stats->total_requests++;
        if (status == 0) {
            warg->stats->success_count++;
        } else {
            warg->stats->error_count++;
        }

        warg->stats->total_latency_ms += latency;
        if (latency < warg->stats->min_latency_ms) warg->stats->min_latency_ms = latency;
        if (latency > warg->stats->max_latency_ms) warg->stats->max_latency_ms = latency;
        pthread_mutex_unlock(&warg->stats->lock);
    }

    return NULL;
}

int main(int argc, char *argv[]) {
    const char *host = (argc > 1) ? argv[1] : "127.0.0.1";
    int port = (argc > 2) ? atoi(argv[2]) : 8080;
    int num_threads = (argc > 3) ? atoi(argv[3]) : 4;
    int reqs_per_thread = (argc > 4) ? atoi(argv[4]) : 10;
    const char *path = (argc > 5) ? argv[5] : "/";

    if (num_threads <= 0 || reqs_per_thread <= 0 || port <= 0) {
        fprintf(stderr, "Usage: %s [host] [port] [threads] [reqs_per_thread] [path]\n", argv[0]);
        fprintf(stderr, "Default: %s 127.0.0.1 8080 4 10 /\n", argv[0]);
        return EXIT_FAILURE;
    }

    int total_expected = num_threads * reqs_per_thread;

    printf("====================================================\n");
    printf(" Multithreaded Web Client / Benchmark\n");
    printf(" Target:        http://%s:%d%s\n", host, port, path);
    printf(" Threads:       %d\n", num_threads);
    printf(" Requests/Thrd: %d (Total: %d requests)\n", reqs_per_thread, total_expected);
    printf("====================================================\n");

    /* Initialize stats */
    client_stats_t stats;
    stats.total_requests = 0;
    stats.success_count = 0;
    stats.error_count = 0;
    stats.total_latency_ms = 0.0;
    stats.min_latency_ms = 1e9;
    stats.max_latency_ms = 0.0;
    pthread_mutex_init(&stats.lock, NULL);

    pthread_t *threads = malloc((size_t)num_threads * sizeof(pthread_t));
    worker_arg_t *args = malloc((size_t)num_threads * sizeof(worker_arg_t));

    struct timeval bench_start, bench_end;
    gettimeofday(&bench_start, NULL);

    /* Launch worker threads */
    for (int i = 0; i < num_threads; ++i) {
        args[i].thread_id = i;
        args[i].host = host;
        args[i].port = port;
        args[i].path = path;
        args[i].requests_per_thread = reqs_per_thread;
        args[i].stats = &stats;

        if (pthread_create(&threads[i], NULL, worker_thread, &args[i]) != 0) {
            perror("Failed to create worker thread");
        }
    }

    /* Wait for all workers to complete */
    for (int i = 0; i < num_threads; ++i) {
        pthread_join(threads[i], NULL);
    }

    gettimeofday(&bench_end, NULL);
    double total_bench_time = get_elapsed_ms(bench_start, bench_end);
    double avg_latency = stats.total_requests > 0 ? (stats.total_latency_ms / stats.total_requests) : 0.0;
    double req_per_sec = (total_bench_time > 0) ? ((double)stats.total_requests / (total_bench_time / 1000.0)) : 0.0;

    printf("\n--- Benchmark Results ---\n");
    printf("Total Requests Sent:    %lu\n", stats.total_requests);
    printf("Successful (200 OK):    %lu\n", stats.success_count);
    printf("Failed / Error:         %lu\n", stats.error_count);
    printf("Total Wall Time:        %.2f ms\n", total_bench_time);
    printf("Throughput:             %.2f requests/sec\n", req_per_sec);
    if (stats.total_requests > 0 && stats.min_latency_ms < 1e8) {
        printf("Min Latency:            %.2f ms\n", stats.min_latency_ms);
        printf("Avg Latency:            %.2f ms\n", avg_latency);
        printf("Max Latency:            %.2f ms\n", stats.max_latency_ms);
    }
    printf("====================================================\n");

    free(threads);
    free(args);
    pthread_mutex_destroy(&stats.lock);

    return (stats.error_count == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
