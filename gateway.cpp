
#include <iostream>
#include <string>
#include <thread>
#include <cerrno>

#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include "logger.hpp"

// Parse an IPv4 address and port.
bool parseAddress(const std::string& address, sockaddr_in& result) {
    size_t separator = address.find(':');

    if (separator == std::string::npos ||
        address.find(':', separator + 1) != std::string::npos) {
        return false;
    }

    std::string ip = address.substr(0, separator);
    std::string portText = address.substr(separator + 1);

    if (portText.empty()) {
        return false;
    }

    int port;

    try {
        size_t processed = 0;
        port = std::stoi(portText, &processed);

        if (processed != portText.size()) {
            return false;
        }
    }
    catch (...) {
        return false;
    }

    if (port < 1 || port > 65535) {
        return false;
    }

    result = {};
    result.sin_family = AF_INET;
    result.sin_port = htons(port);

    if (inet_pton(AF_INET, ip.c_str(), &result.sin_addr) != 1) {
        return false;
    }

    return true;
}

// Send all bytes, handling partial writes.
bool sendAll(int socketFD, const char* data, size_t length) {
    size_t totalSent = 0;

    while (totalSent < length) {
        ssize_t sent = send(
            socketFD,
            data + totalSent,
            length - totalSent,
            MSG_NOSIGNAL
        );

        if (sent < 0) {
            if (errno == EINTR) {
                continue;
            }

            return false;
        }

        if (sent == 0) {
            return false;
        }

        totalSent += static_cast<size_t>(sent);
    }

    return true;
}

// Forward bytes continuously from one socket to another.
void forwardData(
    int sourceSocket,
    int destinationSocket,
    const std::string& direction
) {
    char buffer[4096];

    while (true) {
        ssize_t received = recv(
            sourceSocket,
            buffer,
            sizeof(buffer),
            0
        );

        if (received == 0) {
            // The source has finished sending data.
            // Preserve the opposite direction of communication.
            shutdown(destinationSocket, SHUT_WR);
            return;
        }

        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }

            Logger::log(
                "ERROR",
                direction + " forwarding failed during recv()."
            );

            // Unexpected error: unblock the opposite forwarding thread.
            shutdown(sourceSocket, SHUT_RDWR);
            shutdown(destinationSocket, SHUT_RDWR);
            return;
        }

        if (!sendAll(
                destinationSocket,
                buffer,
                static_cast<size_t>(received))) {

            Logger::log(
                "ERROR",
                direction + " forwarding failed during send()."
            );

            // Unexpected error: terminate this client session.
            shutdown(sourceSocket, SHUT_RDWR);
            shutdown(destinationSocket, SHUT_RDWR);
            return;
        }
    }
}

// Handle one client session.
void handleClient(int clientSocket, sockaddr_in authorizerAddress) {
    char authorizerIP[INET_ADDRSTRLEN] = {};

    // Create a separate connection to the authorizer.
    int authorizerSocket = socket(AF_INET, SOCK_STREAM, 0);

    if (authorizerSocket == -1) {
        Logger::log("ERROR", "Could not create authorizer socket.");
        close(clientSocket);
        return;
    }

    if (connect(
            authorizerSocket,
            reinterpret_cast<sockaddr*>(&authorizerAddress),
            sizeof(authorizerAddress)) == -1) {

        Logger::log("ERROR", "Could not connect to authorizer.");
        close(clientSocket);
        close(authorizerSocket);
        return;
    }

    inet_ntop(
        AF_INET,
        &authorizerAddress.sin_addr,
        authorizerIP,
        sizeof(authorizerIP)
    );

    Logger::log(
        "INFO",
        std::string("Connected client to authorizer ") + authorizerIP
    );

    // Run both forwarding directions concurrently.
    std::thread clientToHost(
        forwardData,
        clientSocket,
        authorizerSocket,
        "Client-to-authorizer"
    );

    std::thread hostToClient(
        forwardData,
        authorizerSocket,
        clientSocket,
        "Authorizer-to-client"
    );

    // Wait for both forwarding directions to finish.
    clientToHost.join();
    hostToClient.join();

    // Release resources after both threads have finished.
    close(clientSocket);
    close(authorizerSocket);

    Logger::log("INFO", "Client session closed.");
}

int main(int argc, char* argv[]) {

    if (argc != 3) {
        std::cerr
            << "Usage: ./gateway <listen_ip:port> <authorizer_ip:port>\n";
        return 1;
    }

    sockaddr_in listenAddress{};
    sockaddr_in authorizerAddress{};

    if (!parseAddress(argv[1], listenAddress)) {
        std::cerr
            << "Error: Invalid listening address: "
            << argv[1] << '\n';
        return 1;
    }

    if (!parseAddress(argv[2], authorizerAddress)) {
        std::cerr
            << "Error: Invalid authorizer address: "
            << argv[2] << '\n';
        return 1;
    }

    Logger::log("INFO", "TCP Gateway starting...");
    Logger::log("INFO", "Addresses validated successfully.");

    int serverSocket = socket(AF_INET, SOCK_STREAM, 0);

    if (serverSocket == -1) {
        Logger::log("ERROR", "Failed to create listening socket.");
        return 1;
    }

    int reuseAddress = 1;

    if (setsockopt(
            serverSocket,
            SOL_SOCKET,
            SO_REUSEADDR,
            &reuseAddress,
            sizeof(reuseAddress)) == -1) {

        Logger::log("ERROR", "Failed to configure socket options.");
        close(serverSocket);
        return 1;
    }

    if (bind(
            serverSocket,
            reinterpret_cast<sockaddr*>(&listenAddress),
            sizeof(listenAddress)) == -1) {

        Logger::log("ERROR", "Failed to bind listening socket.");
        close(serverSocket);
        return 1;
    }

    if (listen(serverSocket, SOMAXCONN) == -1) {
        Logger::log("ERROR", "Failed to start listening.");
        close(serverSocket);
        return 1;
    }

    Logger::log("INFO", "Gateway is now listening for connections.");

    // Accept clients continuously.
    while (true) {
        sockaddr_in clientAddress{};
        socklen_t clientLength = sizeof(clientAddress);

        int clientSocket = accept(
            serverSocket,
            reinterpret_cast<sockaddr*>(&clientAddress),
            &clientLength
        );

        if (clientSocket == -1) {
            if (errno == EINTR) {
                continue;
            }

            Logger::log("ERROR", "Failed to accept client connection.");
            continue;
        }

        char clientIP[INET_ADDRSTRLEN] = {};

        inet_ntop(
            AF_INET,
            &clientAddress.sin_addr,
            clientIP,
            sizeof(clientIP)
        );

        int clientPort = ntohs(clientAddress.sin_port);

        Logger::log(
            "INFO",
            std::string("Client connected from ") +
            clientIP + ":" + std::to_string(clientPort)
        );

        // Each client receives its own worker thread.
        std::thread(
            handleClient,
            clientSocket,
            authorizerAddress
        ).detach();
    }

    close(serverSocket);
    return 0;
}