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
// Each locality looks at all TCP sockets it has open: all have to be marked to
// be closed when another program is run.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP) &&        \
    !defined(HPX_WINDOWS) && !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/include/threads.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <set>
#include <vector>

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

    // Has no peer. (macOS doesn't support SO_ACCEPTCONN. A connection that is
    // just being closed may have none, either.)
    bool is_listening(int const fd)
    {
        sockaddr_storage address{};
        socklen_t size = sizeof(address);
        return ::getpeername(
                   fd, reinterpret_cast<sockaddr*>(&address), &size) != 0 &&
            errno == ENOTCONN;
    }

    // The TCP sockets this process has open
    std::vector<tcp_socket> get_tcp_sockets()
    {
        std::vector<tcp_socket> result;
        for (int fd = 0; fd != max_fd; ++fd)
        {
            sockaddr_storage address{};
            socklen_t size = sizeof(address);
            // fails for anything that isn't a socket
            if (::getsockname(
                    fd, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
                (address.ss_family != AF_INET &&
                    address.ss_family != AF_INET6) ||
                !is_stream(fd))
            {
                continue;
            }

            int const flags = ::fcntl(fd, F_GETFD);
            result.push_back({fd, is_listening(fd),
                flags != -1 && (flags & FD_CLOEXEC) != 0});
        }
        return result;
    }

    // Those that were open before HPX was started: whoever started this
    // process has left them to it
    std::set<int> inherited;
}    // namespace

void check_sockets()
{
    // A connection another thread is just accepting isn't marked yet
    std::vector<tcp_socket> sockets = get_tcp_sockets();
    if (std::any_of(sockets.begin(), sockets.end(), [](tcp_socket const& s) {
            return !s.close_on_exec && !inherited.contains(s.fd);
        }))
    {
        hpx::this_thread::sleep_for(std::chrono::seconds(1));
        sockets = get_tcp_sockets();
    }

    std::size_t listening = 0;
    std::size_t connected = 0;
    for (tcp_socket const& s : sockets)
    {
        if (inherited.contains(s.fd))
        {
            continue;
        }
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

    // The first round makes sure that both localities have sent something
    for (int i = 0; i != 2; ++i)
    {
        for (hpx::id_type const& locality : localities)
        {
            hpx::async(check_sockets_action(), locality).get();
        }
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    for (tcp_socket const& s : get_tcp_sockets())
    {
        inherited.insert(s.fd);
    }

    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
