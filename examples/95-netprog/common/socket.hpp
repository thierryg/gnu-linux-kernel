// SPDX-License-Identifier: BSD-3-Clause
// socket.hpp - minimal RAII layer over the BSD socket API for the C++ examples.
// C++ has no standard networking library (the Networking TS was not merged
// into C++23 nor C++26), so this is what most code bases end up writing: an
// owning file descriptor, errors turned into std::system_error, and helpers
// that loop over short reads and writes.
#pragma once
#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <netinet/in.h>
#include <string>
#include <system_error>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace net {

[[noreturn]] inline void throw_errno(const char *what)
{
    throw std::system_error(errno, std::generic_category(), what);
}

// Owns one file descriptor: move-only, closed by the destructor.
class Fd {
public:
    Fd() = default;
    explicit Fd(int fd) : fd_(fd) {}
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    Fd(Fd &&o) noexcept : fd_(std::exchange(o.fd_, -1)) {}
    Fd &operator=(Fd &&o) noexcept
    {
        if (this != &o) {
            reset();
            fd_ = std::exchange(o.fd_, -1);
        }
        return *this;
    }
    ~Fd() { reset(); }
    int get() const { return fd_; }
    explicit operator bool() const { return fd_ >= 0; }
    void reset()
    {
        if (fd_ >= 0)
            ::close(fd_);
        fd_ = -1;
    }

private:
    int fd_ = -1;
};

inline Fd make_socket(int family, int type, int proto = 0)
{
    int fd = ::socket(family, type | SOCK_CLOEXEC, proto);
    if (fd < 0)
        throw_errno("socket");
    return Fd(fd);
}

template <typename T>
void setopt(const Fd &s, int level, int name, const T &value, const char *what)
{
    if (::setsockopt(s.get(), level, name, &value, sizeof(value)) < 0)
        throw_errno(what);
}

template <typename T> T getopt(const Fd &s, int level, int name, const char *what)
{
    T value{};
    socklen_t len = sizeof(value);
    if (::getsockopt(s.get(), level, name, &value, &len) < 0)
        throw_errno(what);
    return value;
}

// "a.b.c.d:port" or "[v6]:port"
inline std::string to_string(const sockaddr *sa)
{
    char ip[INET6_ADDRSTRLEN] = "?";
    unsigned port = 0;
    if (sa->sa_family == AF_INET) {
        auto *s = reinterpret_cast<const sockaddr_in *>(sa);
        inet_ntop(AF_INET, &s->sin_addr, ip, sizeof(ip));
        port = ntohs(s->sin_port);
        return std::string(ip) + ":" + std::to_string(port);
    }
    auto *s = reinterpret_cast<const sockaddr_in6 *>(sa);
    inet_ntop(AF_INET6, &s->sin6_addr, ip, sizeof(ip));
    port = ntohs(s->sin6_port);
    return "[" + std::string(ip) + "]:" + std::to_string(port);
}

// send everything (MSG_NOSIGNAL: EPIPE instead of a fatal SIGPIPE)
inline void write_all(const Fd &s, const void *buf, size_t len)
{
    auto *p = static_cast<const char *>(buf);
    while (len > 0) {
        ssize_t n = ::send(s.get(), p, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            throw_errno("send");
        }
        p += n;
        len -= static_cast<size_t>(n);
    }
}

} // namespace net
