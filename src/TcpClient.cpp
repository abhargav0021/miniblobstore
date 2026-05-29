#include "miniblobstore/TcpClient.h"

#include <cerrno>
#include <cstring>
#include <string>

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace miniblobstore {
namespace {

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

bool write_all(int fd, const std::string& request)
{
    std::size_t total = 0;
    while (total < request.size()) {
        const auto written = send(fd, request.data() + total, request.size() - total, 0);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        total += static_cast<std::size_t>(written);
    }
    return true;
}

bool read_line(int fd, std::string& response)
{
    response.clear();
    char ch = 0;
    while (response.size() < 1024 * 1024) {
        const auto received = recv(fd, &ch, 1, 0);
        if (received == 0) {
            return !response.empty();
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
        response.push_back(ch);
    }
    return false;
}

}  // namespace

bool tcp_request(const std::string& host, int port, const std::string& request, std::string& response)
{
    addrinfo hints = {};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;

    addrinfo* raw_results = nullptr;
    const std::string port_text = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_text.c_str(), &hints, &raw_results) != 0) {
        return false;
    }

    int fd = -1;
    for (addrinfo* item = raw_results; item != nullptr; item = item->ai_next) {
        fd = socket(item->ai_family, item->ai_socktype, item->ai_protocol);
        if (fd < 0) {
            continue;
        }

        timeval timeout = {};
        timeout.tv_sec = 1;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

        if (connect(fd, item->ai_addr, item->ai_addrlen) == 0) {
            break;
        }

        close(fd);
        fd = -1;
    }
    freeaddrinfo(raw_results);

    if (fd < 0) {
        return false;
    }
    SocketHandle socket(fd);

    return write_all(socket.get(), request) && read_line(socket.get(), response);
}

}  // namespace miniblobstore
