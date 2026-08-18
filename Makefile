CC = gcc
CFLAGS = -Wall -Wextra -O2 -pthread -std=c11

TARGETS = server client

.PHONY: all clean test

all: $(TARGETS)

server: server.c
	$(CC) $(CFLAGS) -o $@ $<

client: client.c
	$(CC) $(CFLAGS) -o $@ $<

test: all
	@echo "Starting server on port 8080 in background..."
	@./server 8080 & SERVER_PID=$$!; \
	sleep 1; \
	echo "Running multithreaded client benchmark (4 threads x 25 requests = 100 requests)..."; \
	./client 127.0.0.1 8080 4 25 /; \
	echo "Testing /stats endpoint..."; \
	./client 127.0.0.1 8080 2 10 /stats; \
	echo "Testing /hello endpoint..."; \
	./client 127.0.0.1 8080 2 10 /hello; \
	echo "Stopping server (PID: $$SERVER_PID)..."; \
	kill -INT $$SERVER_PID 2>/dev/null || true; \
	sleep 1; \
	echo "Test completed successfully!"

clean:
	rm -f $(TARGETS)
