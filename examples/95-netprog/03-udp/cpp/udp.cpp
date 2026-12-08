// SPDX-License-Identifier: BSD-3-Clause
// udp.cpp - UDP with standalone Asio: server, connected client, multicast.
//   udp server PORT N | client HOST PORT MSG
//   udp mrecv GROUP PORT IFADDR N | msend GROUP PORT IFADDR MSG
// Asio's socket options are typed wrappers over setsockopt():
// multicast::join_group = IP_ADD_MEMBERSHIP, outbound_interface =
// IP_MULTICAST_IF, hops = IP_MULTICAST_TTL. Timeouts are written as a race
// between the receive and a timer (awaitable operator ||), the Asio idiom.
#include <asio.hpp>
#include <asio/experimental/awaitable_operators.hpp>
#include <chrono>
#include <iostream>
#include <string>

using namespace asio::experimental::awaitable_operators;
using asio::awaitable;
using asio::use_awaitable;
using asio::ip::udp;
using namespace std::chrono_literals;

// receive N datagrams (5 s timeout each); echo them if asked
static awaitable<void> receive(udp::socket &s, int n, bool echo)
{
    asio::steady_timer t(s.get_executor());
    char buf[2048];
    for (int i = 0; i < n; ++i) {
        udp::endpoint peer;
        t.expires_after(5s);
        auto r = co_await (s.async_receive_from(asio::buffer(buf), peer, use_awaitable) ||
                           t.async_wait(use_awaitable));
        if (r.index() == 1) {
            std::cout << "cpp: timeout" << std::endl;
            co_return;
        }
        std::size_t len = std::get<0>(r);
        std::cout << "cpp: " << len << " bytes from " << peer << ": "
                  << std::string(buf, len) << std::endl;
        if (echo)
            co_await s.async_send_to(asio::buffer(buf, len), peer, use_awaitable);
    }
}

static awaitable<void> run(int argc, char **argv)
{
    auto ex = co_await asio::this_coro::executor;
    std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "server" && argc == 4) {
        udp::socket s(ex, udp::endpoint(udp::v4(), std::stoi(argv[2])));
        std::cout << "cpp: udp server on " << s.local_endpoint() << std::endl;
        co_await receive(s, std::stoi(argv[3]), true);
    } else if (cmd == "client" && argc == 5) {
        udp::socket s(ex, udp::v4());
        s.connect(udp::endpoint(asio::ip::make_address(argv[2]), std::stoi(argv[3])));
        s.send(asio::buffer(std::string(argv[4])));
        asio::steady_timer t(ex, 1s);
        char buf[2048];
        // operator|| waits for the first operation that *succeeds*: an error
        // (ECONNREFUSED) would be dropped and the timer would win. as_tuple
        // turns the error into a value, so the receive always "succeeds".
        auto r = co_await (s.async_receive(asio::buffer(buf),
                                           asio::as_tuple(use_awaitable)) ||
                           t.async_wait(use_awaitable));
        if (r.index() == 1) {
            std::cout << "cpp client: timeout" << std::endl;
            co_return;
        }
        auto [ec, len] = std::get<0>(r);
        if (ec)
            std::cout << "cpp client: recv: " << ec.message() << std::endl;
        else
            std::cout << "cpp client: reply \"" << std::string(buf, len)
                      << "\" from " << s.remote_endpoint() << std::endl;
    } else if (cmd == "mrecv" && argc == 6) {
        auto group = asio::ip::make_address_v4(argv[2]);
        auto ifa = asio::ip::make_address_v4(argv[4]);
        udp::socket s(ex, udp::v4());
        s.set_option(udp::socket::reuse_address(true));
        s.bind(udp::endpoint(udp::v4(), std::stoi(argv[3])));
        s.set_option(asio::ip::multicast::join_group(group, ifa));
        std::cout << "cpp: joined " << group << " on " << ifa << ", port " << argv[3]
                  << std::endl;
        co_await receive(s, std::stoi(argv[5]), false);
    } else if (cmd == "msend" && argc == 6) {
        udp::socket s(ex, udp::v4());
        s.set_option(asio::ip::multicast::outbound_interface(
            asio::ip::make_address_v4(argv[4])));
        s.set_option(asio::ip::multicast::hops(1));
        s.set_option(asio::ip::multicast::enable_loopback(false));
        udp::endpoint g(asio::ip::make_address(argv[2]), std::stoi(argv[3]));
        s.send_to(asio::buffer(std::string(argv[5])), g);
        std::cout << "cpp: sent \"" << argv[5] << "\" to " << g << " via " << argv[4]
                  << std::endl;
    } else {
        std::cerr << "usage: see the comment at the top of udp.cpp\n";
    }
}

int main(int argc, char **argv)
{
    asio::io_context io;
    asio::co_spawn(io, run(argc, argv), [](std::exception_ptr e) {
        if (e)
            try {
                std::rethrow_exception(e);
            } catch (const std::exception &x) {
                std::cerr << "cpp: " << x.what() << '\n';
            }
    });
    io.run();
}
