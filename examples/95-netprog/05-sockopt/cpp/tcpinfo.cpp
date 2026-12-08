// SPDX-License-Identifier: BSD-3-Clause
// tcpinfo.cpp - socket options and TCP_INFO from C++ (net::setopt/getopt).
//   tcpinfo HOST PORT BYTES [CC]
// The templates of socket.hpp make getsockopt() type-safe: the size passed
// to the kernel is sizeof(T), and struct tcp_info comes from <linux/tcp.h>.
#include <linux/tcp.h>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
#include "../../common/socket.hpp"

int main(int argc, char **argv)
{
    if (argc < 4) {
        std::fprintf(stderr, "usage: tcpinfo HOST PORT BYTES [CC]\n");
        return 2;
    }
    try {
        net::Fd s = net::make_socket(AF_INET, SOCK_STREAM);
        net::setopt(s, IPPROTO_TCP, TCP_NODELAY, 1, "TCP_NODELAY");
        net::setopt(s, SOL_SOCKET, SO_KEEPALIVE, 1, "SO_KEEPALIVE");
        net::setopt(s, IPPROTO_TCP, TCP_KEEPIDLE, 60, "TCP_KEEPIDLE");
        net::setopt(s, IPPROTO_TCP, TCP_KEEPINTVL, 10, "TCP_KEEPINTVL");
        net::setopt(s, IPPROTO_TCP, TCP_KEEPCNT, 5, "TCP_KEEPCNT");
        net::setopt(s, SOL_SOCKET, SO_SNDBUF, 65536, "SO_SNDBUF");
        if (argc > 4) {
            std::string cc = argv[4]; // a string option: pass its length
            if (::setsockopt(s.get(), IPPROTO_TCP, TCP_CONGESTION, cc.data(),
                             static_cast<socklen_t>(cc.size())) < 0)
                net::throw_errno("TCP_CONGESTION");
        }
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(static_cast<uint16_t>(std::stoi(argv[2])));
        inet_pton(AF_INET, argv[1], &a.sin_addr);
        if (::connect(s.get(), reinterpret_cast<sockaddr *>(&a), sizeof(a)) < 0)
            net::throw_errno("connect");
        auto cc = net::getopt<std::array<char, 16>>(s, IPPROTO_TCP, TCP_CONGESTION,
                                                    "TCP_CONGESTION");
        auto gi = [&](int level, int name) {
            return net::getopt<int>(s, level, name, "getsockopt");
        };
        std::printf("cpp: nodelay=%d keepalive=%d idle=%d intvl=%d cnt=%d\n",
                    gi(IPPROTO_TCP, TCP_NODELAY), gi(SOL_SOCKET, SO_KEEPALIVE),
                    gi(IPPROTO_TCP, TCP_KEEPIDLE), gi(IPPROTO_TCP, TCP_KEEPINTVL),
                    gi(IPPROTO_TCP, TCP_KEEPCNT));
        std::printf("cpp: SO_SNDBUF set 65536, got %d (doubled); SO_RCVBUF %d; "
                    "congestion %s\n", gi(SOL_SOCKET, SO_SNDBUF),
                    gi(SOL_SOCKET, SO_RCVBUF), cc.data());
        long total = std::stol(argv[3]);
        std::vector<char> buf(65536);
        auto t0 = std::chrono::steady_clock::now();
        for (long left = total; left > 0;) {
            size_t n = std::min<long>(left, static_cast<long>(buf.size()));
            net::write_all(s, buf.data(), n);
            left -= static_cast<long>(n);
        }
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0).count();
        auto ti = net::getopt<tcp_info>(s, IPPROTO_TCP, TCP_INFO, "TCP_INFO");
        std::printf("cpp: sent %ld bytes in %lld ms; TCP_INFO (%zu bytes):\n", total,
                    static_cast<long long>(ms), sizeof(ti));
        std::printf("cpp:   rtt=%u us rttvar=%u us min_rtt=%u us snd_mss=%u pmtu=%u\n",
                    ti.tcpi_rtt, ti.tcpi_rttvar, ti.tcpi_min_rtt, ti.tcpi_snd_mss,
                    ti.tcpi_pmtu);
        std::printf("cpp:   snd_cwnd=%u ssthresh=%u total_retrans=%u lost=%u "
                    "unacked=%u\n", ti.tcpi_snd_cwnd, ti.tcpi_snd_ssthresh,
                    ti.tcpi_total_retrans, ti.tcpi_lost, ti.tcpi_unacked);
        std::printf("cpp:   delivery_rate=%.1f Mbit/s bytes_acked=%llu wscale=%u/%u\n",
                    static_cast<double>(ti.tcpi_delivery_rate) * 8 / 1e6,
                    static_cast<unsigned long long>(ti.tcpi_bytes_acked),
                    ti.tcpi_snd_wscale, ti.tcpi_rcv_wscale);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "cpp: %s\n", e.what());
        return 1;
    }
}
