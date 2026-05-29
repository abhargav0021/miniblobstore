#include "miniblobstore/KvStore.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <sstream>
#include <string>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

volatile std::sig_atomic_t should_stop = 0;

void handle_signal(int)
{
    should_stop = 1;
}

class SocketHandle {
public:
    explicit SocketHandle(int fd)
        : fd_(fd)
    {
    }

    ~SocketHandle()
    {
        if (fd_ >= 0) {
            close(fd_);
        }
    }

    int get() const
    {
        return fd_;
    }

private:
    int fd_;
};

bool read_line(int fd, std::string& line)
{
    line.clear();
    char ch = 0;
    while (line.size() < 1024 * 1024) {
        const auto received = recv(fd, &ch, 1, 0);
        if (received == 0) {
            return !line.empty();
        }
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (ch == '\n') {
            return true;
        }
        line.push_back(ch);
    }
    return false;
}

void write_response(int fd, const std::string& response)
{
    std::size_t total = 0;
    while (total < response.size()) {
        const auto written = send(fd, response.data() + total, response.size() - total, 0);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        total += static_cast<std::size_t>(written);
    }
}

bool contains_space(const std::string& value)
{
    return value.empty() || value.find_first_of(" \t\r\n") != std::string::npos;
}

void handle_client(int client_fd, miniblobstore::KvStore& store)
{
    std::string line;
    if (!read_line(client_fd, line)) {
        return;
    }

    // Wire protocol: one ASCII line per request. Keys and values are whitespace-free
    // tokens. Requests are `GET <key>`, `PUT <key> <value>`, and `DEL <key>`.
    // Responses are `VALUE <timestamp> <value>`, `NOT_FOUND`, `OK <timestamp>`,
    // or `ERR <message>`, each terminated by `\n`.
    try {
        std::istringstream stream(line);
        std::string command;
        stream >> command;
        if (command == "GET") {
            std::string key;
            stream >> key;
            if (!stream || contains_space(key)) {
                write_response(client_fd, "ERR usage: GET <key>\n");
                return;
            }
            const auto record = store.get_record(key);
            if (!record.has_value()) {
                write_response(client_fd, "NOT_FOUND\n");
                return;
            }
            write_response(client_fd, "VALUE " + std::to_string(record->timestamp) + " " + record->value + "\n");
        } else if (command == "PUT") {
            std::string key;
            std::string value;
            stream >> key >> value;
            if (!stream || contains_space(key) || contains_space(value)) {
                write_response(client_fd, "ERR usage: PUT <key> <value>\n");
                return;
            }
            const std::uint64_t timestamp = store.put_with_timestamp(key, value);
            write_response(client_fd, "OK " + std::to_string(timestamp) + "\n");
        } else if (command == "DEL") {
            std::string key;
            stream >> key;
            if (!stream || contains_space(key)) {
                write_response(client_fd, "ERR usage: DEL <key>\n");
                return;
            }
            const std::uint64_t timestamp = store.remove_with_timestamp(key);
            write_response(client_fd, "OK " + std::to_string(timestamp) + "\n");
        } else {
            write_response(client_fd, "ERR unknown command\n");
        }
    } catch (const std::exception& error) {
        write_response(client_fd, std::string("ERR ") + error.what() + "\n");
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    if (argc != 3) {
        std::cerr << "usage: " << argv[0] << " <port> <data-file>\n";
        return 1;
    }

    std::signal(SIGTERM, handle_signal);
    std::signal(SIGINT, handle_signal);

    const int port = std::stoi(argv[1]);
    miniblobstore::KvStore store(argv[2]);

    const int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        std::cerr << "socket failed\n";
        return 1;
    }
    SocketHandle server(server_fd);

    int reuse = 1;
    setsockopt(server.get(), SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<std::uint16_t>(port));

    if (bind(server.get(), reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        std::cerr << "bind failed on port " << port << '\n';
        return 1;
    }
    if (listen(server.get(), 64) != 0) {
        std::cerr << "listen failed\n";
        return 1;
    }

    while (!should_stop) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(server.get(), &read_fds);
        timeval timeout = {};
        timeout.tv_sec = 1;
        const int ready = select(server.get() + 1, &read_fds, nullptr, nullptr, &timeout);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::cerr << "select failed\n";
            return 1;
        }
        if (ready == 0) {
            continue;
        }

        const int client_fd = accept(server.get(), nullptr, nullptr);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::cerr << "accept failed\n";
            return 1;
        }
        SocketHandle client(client_fd);
        handle_client(client.get(), store);
    }

    return 0;
}
