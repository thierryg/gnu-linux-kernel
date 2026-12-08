// SPDX-License-Identifier: BSD-3-Clause
// asio_echo.cpp - TCP echo server with standalone Asio and C++20 coroutines.
//   asio_echo PORT [THREADS]
// One io_context, a reactor built on epoll (asio/detail/epoll_reactor.hpp),
// run by THREADS threads (default 1). Each connection is a coroutine: the
// code reads like the blocking version, but every co_await suspends the
// coroutine and returns to the event loop instead of blocking a thread.
#include <asio.hpp>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using asio::awaitable;
using asio::use_awaitable;
using asio::ip::tcp;

static awaitable<void> session(tcp::socket s)
{
    char buf[65536];
    try {
        for (;;) {
            std::size_t n = co_await s.async_read_some(asio::buffer(buf), use_awaitable);
            // async_write loops until every byte is sent (partial writes)
            co_await asio::async_write(s, asio::buffer(buf, n), use_awaitable);
        }
    } catch (const std::system_error &) {
        // asio::error::eof or a reset: the socket closes in ~basic_socket()
    }
}

static awaitable<void> listener(tcp::acceptor ac)
{
    for (;;) {
        tcp::socket s = co_await ac.async_accept(use_awaitable);
        asio::co_spawn(ac.get_executor(), session(std::move(s)), asio::detached);
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: asio_echo PORT [THREADS]\n");
        return 2;
    }
    auto port = static_cast<unsigned short>(std::stoi(argv[1]));
    int threads = argc > 2 ? std::stoi(argv[2]) : 1;
    asio::io_context io(threads);
    // v6() + v6_only(false) = dual stack; reuse_address = SO_REUSEADDR
    tcp::acceptor ac(io);
    ac.open(tcp::v6());
    ac.set_option(asio::ip::v6_only(false));
    ac.set_option(tcp::acceptor::reuse_address(true));
    ac.bind(tcp::endpoint(tcp::v6(), port));
    ac.listen(asio::socket_base::max_listen_connections);
    asio::signal_set sigs(io, SIGINT, SIGTERM); // delivered via a self-pipe
    sigs.async_wait([&](auto, int) { io.stop(); });
    asio::co_spawn(io, listener(std::move(ac)), asio::detached);
    std::printf("cpp asio server on port %u, %d thread(s)\n", port, threads);
    std::fflush(stdout);
    std::vector<std::thread> pool;
    for (int i = 1; i < threads; ++i)
        pool.emplace_back([&io] { io.run(); });
    io.run();
    for (auto &t : pool)
        t.join();
    std::printf("cpp asio server: stopped\n");
}
