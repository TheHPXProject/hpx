//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Programs that a locality starts must not inherit the sockets of its TCP
// parcelport. One that did kept the locality's port in use after the locality
// had ended, so a new one couldn't use it. If it was a locality itself that
// was still connecting to the one that had ended, it connected to its own copy
// of the listening socket, and waited forever for an answer.
//
// Each locality looks at all sockets of the TCP parcelport it has open: all have
// to be marked to be closed when another program is run.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP) &&        \
    !defined(HPX_WINDOWS) && !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/include/threads.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>

namespace {

    // File descriptors are given out from the lowest free one, and this test
    // opens few files
    constexpr int max_fd = 1024;

    struct tcp_socket
    {
        int fd;
        bool listening;
        bool close_on_exec;
    };

    bool is_stream(int const fd)
    {
        int type = 0;
        socklen_t size = sizeof(type);
        return ::getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) == 0 &&
            type == SOCK_STREAM;
    }

    // 0 if the address isn't one of TCP
    std::uint16_t get_port(sockaddr_storage const& address)
    {
        if (address.ss_family == AF_INET)
        {
            return ntohs(
                reinterpret_cast<sockaddr_in const&>(address).sin_port);
        }
        if (address.ss_family == AF_INET6)
        {
            return ntohs(
                reinterpret_cast<sockaddr_in6 const&>(address).sin6_port);
        }
        return 0;
    }

    // The TCP parcelport's sockets this process has open: one end of each has
    // one of the given ports, those the localities listen on. Other libraries
    // may have sockets as well (MPI, UCX), which HPX doesn't mark.
    std::vector<tcp_socket> get_tcp_sockets(
        std::vector<std::uint16_t> const& ports)
    {
        std::vector<tcp_socket> result;
        for (int fd = 0; fd != max_fd; ++fd)
        {
            sockaddr_storage address{};
            socklen_t size = sizeof(address);
            // fails for anything that isn't a socket
            if (::getsockname(
                    fd, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
                !is_stream(fd))
            {
                continue;
            }
            std::uint16_t const port = get_port(address);

            // A socket that listens has no peer. (macOS doesn't support
            // SO_ACCEPTCONN. A connection that is just being closed may have
            // none, either.)
            sockaddr_storage peer{};
            size = sizeof(peer);
            bool const listening =
                ::getpeername(fd, reinterpret_cast<sockaddr*>(&peer), &size) !=
                    0 &&
                errno == ENOTCONN;

            auto const is_ours = [&ports](std::uint16_t const p) {
                return std::find(ports.begin(), ports.end(), p) != ports.end();
            };
            if (!is_ours(port) && !is_ours(get_port(peer)))
            {
                continue;
            }

            // fails if another thread has just closed the socket
            int const flags = ::fcntl(fd, F_GETFD);
            if (flags != -1)
            {
                result.push_back({fd, listening, (flags & FD_CLOEXEC) != 0});
            }
        }
        return result;
    }
}    // namespace

// The port this locality listens on
std::uint16_t get_parcel_port()
{
    return hpx::util::from_string<std::uint16_t>(
        hpx::get_config_entry("hpx.parcel.port", "0"));
}
HPX_PLAIN_ACTION(get_parcel_port)

void check_sockets(std::vector<std::uint16_t> const& ports)
{
    // A connection another thread is just accepting isn't marked yet
    std::vector<tcp_socket> sockets = get_tcp_sockets(ports);
    if (std::any_of(sockets.begin(), sockets.end(),
            [](tcp_socket const& s) { return !s.close_on_exec; }))
    {
        hpx::this_thread::sleep_for(std::chrono::seconds(1));
        sockets = get_tcp_sockets(ports);
    }

    std::size_t listening = 0;
    std::size_t connected = 0;
    for (tcp_socket const& s : sockets)
    {
        ++(s.listening ? listening : connected);
        HPX_TEST_MSG(s.close_on_exec,
            s.listening ? "listening socket is inherited" :
                          "connected socket is inherited");
    }

    // The parcelport's sockets were found: the one it listens on, one it has
    // accepted, and one it has connected. The latter two are there as this
    // locality was sent this action, and has sent something itself before.
    HPX_TEST_LTE(static_cast<std::size_t>(1), listening);
    HPX_TEST_LTE(static_cast<std::size_t>(2), connected);
}
HPX_PLAIN_ACTION(check_sockets)

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    HPX_TEST_EQ(localities.size(), static_cast<std::size_t>(2));

    // This also makes sure that both localities have sent something
    std::vector<std::uint16_t> ports;
    for (hpx::id_type const& locality : localities)
    {
        ports.push_back(hpx::async(get_parcel_port_action(), locality).get());
        HPX_TEST_NEQ(ports.back(), static_cast<std::uint16_t>(0));
    }

    for (hpx::id_type const& locality : localities)
    {
        hpx::async(check_sockets_action(), locality, ports).get();
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
