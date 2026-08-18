# Multithreaded Web Client-Server in C (pthreads)

A lightweight, clean, and modular HTTP client-server implementation in C using standard POSIX threads (`pthreads`) and BSD sockets.

---

## 📁 Project Structure

All files reside in the root directory for simplicity:

```
.
├── server.c      # Multithreaded HTTP server using pthreads
├── client.c      # Multithreaded HTTP client & benchmark tool
├── Makefile      # Build and test automation
└── README.md     # Documentation and usage guide
```

---

## 🚀 Quick Start

### 1. Build Both Server and Client
```bash
make
```

### 2. Run Automated Integration Test
```bash
make test
```
This builds both binaries, spins up the server in the background, executes concurrent client requests across multiple endpoints, and gracefully shuts down the server.

---

## 🖥️ Running the Server

Start the server on default port `8080` (or pass a custom port):

```bash
./server 8080
```

### Supported HTTP Endpoints
- `GET /` or `GET /index.html` : Serves HTML welcome landing page.
- `GET /stats` : Returns live server metrics (total requests, active threads, uptime) in JSON format.
- `GET /hello` : Plain text greeting.
- `POST /echo` : Echoes back the request payload.

### Test with Browser or `curl`
```bash
curl http://localhost:8080/
curl http://localhost:8080/stats
curl http://localhost:8080/hello
curl -X POST -d "Hello C Server!" http://localhost:8080/echo
```

---

## ⚡ Running the Multithreaded Client

The client sends concurrent HTTP requests using multiple worker pthreads and measures latency and throughput.

```bash
./client [host] [port] [threads] [requests_per_thread] [path]
```

### Examples:
- **Default run** (4 threads, 10 req/thread, path `/`):
  ```bash
  ./client
  ```

- **High-concurrency benchmark** (8 threads, 50 req/thread = 400 total requests):
  ```bash
  ./client 127.0.0.1 8080 8 50 /
  ```

- **Benchmark `/stats` endpoint**:
  ```bash
  ./client 127.0.0.1 8080 4 25 /stats
  ```

### Sample Output:
```text
====================================================
 Multithreaded Web Client / Benchmark
 Target:        http://127.0.0.1:8080/
 Threads:       4
 Requests/Thrd: 25 (Total: 100 requests)
====================================================

--- Benchmark Results ---
Total Requests Sent:    100
Successful (200 OK):    100
Failed / Error:         0
Total Wall Time:        5.42 ms
Throughput:             18450.18 requests/sec
Min Latency:            0.08 ms
Avg Latency:            0.20 ms
Max Latency:            1.15 ms
====================================================
```

---

## ⚙️ Concurrency & Architecture Details

### Server Design (`server.c`)
- **Connection Model**: Accept-and-Dispatch pattern. The main loop accepts new TCP client sockets and creates a detached POSIX thread (`PTHREAD_CREATE_DETACHED`) for each connection.
- **Thread Safety**: Global server statistics (`total_requests`, `active_threads`, `start_time`) are protected using a POSIX mutex (`pthread_mutex_t`).
- **Signal Handling**: Catches `SIGINT` (Ctrl+C) and `SIGTERM` to perform clean socket teardown and print summary statistics. Ignores `SIGPIPE` to prevent crashes on sudden client disconnects.

### Client Design (`client.c`)
- **Worker Threads**: Spawns $N$ concurrent worker pthreads (`pthread_create`).
- **Workload**: Each worker independently establishes a TCP connection, sends an HTTP `GET` request, reads the response, and records latency with microsecond resolution (`gettimeofday`).
- **Aggregation**: Collects latency, success/failure counts safely using `pthread_mutex_t`, and waits for completion using `pthread_join`.

---

## 🧹 Cleaning Up

```bash
make clean
```
