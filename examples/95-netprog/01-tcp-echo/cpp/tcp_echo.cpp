// SPDX-License-Identifier: BSD-3-Clause
// tcp_echo.cpp - blocking TCP echo server and client in C++20, RAII sockets.
//   tcp_echo server PORT [MAXCONN] | client HOST PORT MESSAGE
// Same behavior as the C version: dual-stack [::]:PORT listener, getaddrinfo()
// client, half-close after the request. Errors are std::system_error
// exceptions; every descriptor is closed by net::Fd's destructor, including on
// the error paths, which is the main thing C++ brings over C here.
#include <csignal>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include "../../common/socket.hpp"

namespace {

volatile std::sig_atomic_t stop_flag = 0;

void serve(const std::string &port, long maxconn)
{
    struct sigaction sa {};
    sa.sa_handler = [](int) { stop_flag = 1; }; // no SA_RESTART: accept() -> EINTR
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    net::Fd ls = net::make_socket(AF_INET6, SOCK_STREAM);
    net::setopt(ls, SOL_SOCKET, SO_REUSEADDR, 1, "SO_REUSEADDR");
    net::setopt(ls, IPPROTO_IPV6, IPV6_V6ONLY, 0, "IPV6_V6ONLY");
    sockaddr_in6 a{};
    a.sin6_family = AF_INET6;
    a.sin6_addr = in6addr_any;
    a.sin6_port = htons(static_cast<uint16_t>(std::stoi(port)));
    if (::bind(ls.get(), reinterpret_cast<sockaddr *>(&a), sizeof(a)) < 0)
        net::throw_errno("bind");
    if (::listen(ls.get(), SOMAXCONN) < 0)
        net::throw_errno("listen");
    std::cout << "cpp server: listening on [::]:" << port << std::endl;

    long served = 0;
    while (!stop_flag && (maxconn == 0 || served < maxconn)) {
        sockaddr_storage peer{};
        socklen_t plen = sizeof(peer);
        int c = ::accept4(ls.get(), reinterpret_cast<sockaddr *>(&peer), &plen,
                          SOCK_CLOEXEC);
        if (c < 0) {
            if (errno == EINTR)
                continue;
            net::throw_errno("accept4");
        }
        net::Fd conn(c);
        std::cout << "cpp server: connection from "
                  << net::to_string(reinterpret_cast<sockaddr *>(&peer)) << std::endl;
        char buf[4096];
        for (;;) {
            ssize_t n = ::read(conn.get(), buf, sizeof(buf));
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0)
                net::throw_errno("read");
            if (n == 0)
                break;
            net::write_all(conn, buf, static_cast<size_t>(n));
        }
        ++served; // conn closed here, by ~Fd()
    }
    std::cout << "cpp server: " << (stop_flag ? "signal received, exiting" : "done")
              << " after " << served << " connection(s)" << std::endl;
}

void client(const char *host, const char *port, const std::string &msg)
{
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *raw = nullptr;
    if (int e = ::getaddrinfo(host, port, &hints, &raw); e != 0)
        throw std::runtime_error(std::string("getaddrinfo: ") + gai_strerror(e));
    // unique_ptr with a custom deleter: freeaddrinfo() runs on every path
    std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> res(raw, freeaddrinfo);

    net::Fd s;
    const addrinfo *ai = res.get();
    for (; ai; ai = ai->ai_next) {
        net::Fd t = net::make_socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (::connect(t.get(), ai->ai_addr, ai->ai_addrlen) == 0) {
            s = std::move(t);
            break;
        }
    }
    if (!s)
        net::throw_errno("connect");
    std::cout << "cpp client: connected to " << net::to_string(ai->ai_addr) << std::endl;
    net::write_all(s, msg.data(), msg.size());
    ::shutdown(s.get(), SHUT_WR);
    std::string echo;
    char buf[4096];
    ssize_t n;
    while ((n = ::read(s.get(), buf, sizeof(buf))) > 0)
        echo.append(buf, static_cast<size_t>(n));
    if (n < 0)
        net::throw_errno("read");
    std::cout << "cpp client: echo \"" << echo << "\" (" << echo.size() << " bytes)\n";
}

} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc >= 3 && std::strcmp(argv[1], "server") == 0) {
            serve(argv[2], argc > 3 ? std::stol(argv[3]) : 0);
            return 0;
        }
        if (argc == 5 && std::strcmp(argv[1], "client") == 0) {
            client(argv[2], argv[3], argv[4]);
            return 0;
        }
    } catch (const std::exception &e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
    std::cerr << "usage: tcp_echo server PORT [MAXCONN] | client HOST PORT MSG\n";
    return 2;
}
