// SPDX-License-Identifier: BSD-3-Clause
// sigpipe.cpp - write twice to a TCP peer that has closed, from C++.
//   sigpipe HOST PORT [nosignal]
// Like C: the default action of SIGPIPE terminates the process, and nothing
// in the C++ runtime changes it. net::write_all() of socket.hpp passes
// MSG_NOSIGNAL ("nosignal"), raw ::write() does not.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include "../../common/socket.hpp"

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    net::Fd s = net::make_socket(AF_INET, SOCK_STREAM);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(std::stoi(argv[2])));
    inet_pton(AF_INET, argv[1], &a.sin_addr);
    if (::connect(s.get(), reinterpret_cast<sockaddr *>(&a), sizeof(a)) < 0)
        net::throw_errno("connect");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    for (int i = 1; i <= 2; ++i) {
        try {
            if (argc > 3) {
                net::write_all(s, "x", 1);
            } else if (::write(s.get(), "x", 1) < 0) {
                net::throw_errno("write");
            }
            std::printf("cpp: write %d: ok\n", i);
        } catch (const std::system_error &e) {
            std::printf("cpp: write %d: %s\n", i, e.what());
        }
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}
