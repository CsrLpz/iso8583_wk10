
# C++ TCP Gateway

## Overview

A TCP gateway implemented in C++17 that acts as a transparent proxy between a client (POS) and an authorizer (HOST).

The gateway forwards raw TCP data in both directions without modifying or interpreting the payload. It supports concurrent client connections, persistent connections, and binary data.

## Requirements

- Linux or WSL
- C++17-compatible compiler (`g++`)
- POSIX sockets
- POSIX threads
- Python 3.9+ (for automated tests)

## Project Structure

```text
workspace/
├── gateway.cpp
├── logger.hpp
├── test_gateway.py
├── README.md
└── gateway          # Generated executable
```

## Compilation

From the project directory, run:

```bash
g++ -std=c++17 -Wall -Wextra -pthread gateway.cpp -o gateway
```

## Execution

Syntax:

```bash
./gateway <listen_ip:port> <authorizer_ip:port>
```

Example:

```bash
./gateway 0.0.0.0:8600 127.0.0.1:8583
```

The first address is where the gateway accepts client connections. The second address identifies the authorizer server.

## Architecture

1. The main thread creates the listening socket and waits for incoming connections.
2. Each accepted client receives an independent worker thread.
3. The worker establishes a separate TCP connection to the authorizer.
4. Two forwarding threads handle bidirectional communication:
   - Client to authorizer.
   - Authorizer to client.
5. When the session ends, its threads are joined and its sockets are closed.

## Data Forwarding

The gateway operates at the TCP transport level.

- **TCP stream handling:** TCP does not preserve application message boundaries. The gateway forwards the byte stream without assuming that one `recv()` call represents one complete ISO 8583 message.
- **Partial writes:** `sendAll()` continues sending until all received bytes have been forwarded or an error occurs.
- **Binary data:** The gateway forwards raw bytes, including null bytes and non-printable values.
- **Persistent connections:** Multiple messages can travel through the same TCP connection.
- **Half-close handling:** When one direction reaches EOF, the gateway uses `shutdown()` to close the corresponding sending direction while allowing the reverse direction to finish.
- **Error handling:** Unexpected forwarding errors trigger socket shutdown to unblock the opposite forwarding thread.

## Automated Tests

Run the test suite with:

```bash
python3 test_gateway.py --gateway-cmd './gateway {listen} {authorizer}'
```

The test suite covers:

1. Basic request and response forwarding.
2. Multiple messages over a persistent connection.
3. Two concurrent clients.
4. Client reconnection after a previous session.
5. Binary byte preservation.

All five public tests passed.

These tests validate TCP transport behavior. They do not validate ISO 8583 message specifications or transaction processing.

## Docker Simulator Integration

The gateway was also tested with the course ISO 8583 simulator.

Example setup:

- Simulator server: `127.0.0.1:8583`
- Gateway listening address: `0.0.0.0:8600`
- Gateway authorizer address: `127.0.0.1:8583`
- Simulator client connects to: `host.docker.internal:8600`

A simulated authorization exchange completed successfully:

- Request MTI: `0100`
- Response MTI: `0110`
- Response code (DE39): `00` — Approved
- Client result: `FLOW COMPLETE after leg 2`

This confirms that the gateway successfully relayed a real simulator authorization exchange without modifying the message payload.

## Current Limitations

- IPv4 addresses only.
- No ISO 8583 parsing, validation, or modification.
- No transaction authorization logic; this belongs to the authorizer.
- No graceful shutdown mechanism.
- Thread creation exceptions are not explicitly handled.

## Purpose

This project demonstrates TCP socket programming, bidirectional data forwarding, concurrency, connection management, and integration with an ISO 8583 simulator.


## Technical Questions and Answers

### 1. Why can one `recv()` return only part of an ISO 8583 message?

TCP is a byte-stream protocol. It does not preserve application message boundaries. A single `recv()` call may return only part of a message, one complete message, or multiple messages combined. Therefore, the application must handle the received bytes without assuming that each read corresponds to one complete ISO 8583 message.

### 2. What is the difference between the listening socket and an accepted socket?

The listening socket waits for incoming connection requests and remains open to accept new clients. When `accept()` receives a connection, it returns a new socket dedicated to communicating with that specific client. The listening socket continues accepting other connections.

### 3. Why does a successful `send()` not always mean that all requested bytes were sent?

The `send()` system call may transmit fewer bytes than requested, even when it succeeds. It returns the number of bytes actually sent. Therefore, the gateway uses a `sendAll()` function that repeatedly calls `send()` until all bytes have been transmitted or an error occurs.

### 4. How can the gateway serve several long-lived client connections concurrently?

The gateway uses multithreading. The main thread continuously accepts incoming connections, and each client receives an independent worker thread. Each worker establishes its own connection to the authorizer and uses two additional threads for bidirectional data forwarding. This allows multiple client sessions to operate concurrently.

### 5. When one authorizer connection fails, what should happen to the other active clients?

Only the affected client session should be terminated and cleaned up. Its sockets are shut down and its forwarding threads are allowed to finish. Other client sessions have independent connections and threads, so they should continue operating without interruption.