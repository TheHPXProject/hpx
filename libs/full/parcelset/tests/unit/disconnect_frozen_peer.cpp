//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality leaves with hpx::disconnect() while it still sends to another one
// that is frozen: alive, but not receiving anything (#8763). It must not wait
// for the frozen locality for longer than flush_timeout.
//
// Locality 1 stops the process of locality 2 (SIGSTOP), sends it more than the
// network takes without a receiver, and disconnects. Locality 2 is continued
// only once locality 1 has given up on it: when the write handler of a parcel
// that couldn't be sent is called with an error. Were locality 1 to wait for
// locality 2, that wouldn't happen, and locality 2 would never answer locality
// 0, which waits for that.
//
// After that everything has to end normally. This matters for the parcelports
// whose localities can end only together (MPI, and those starting with it):
// locality 2 may have received the first part of a message, and has to get the
// rest of it, or to do without it.
//
// The first large chunk sent to a locality also makes the device conduit (if
// there is one) ask that locality for its address, which it doesn't answer
// while it is frozen.
//
// All localities have to run on the same node.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

using namespace std::chrono_literals;

// the time limit of the flush, and a generous one for the test to notice that
// locality 1 waits for longer
constexpr char const* flush_timeout = "2000";
constexpr auto test_deadline = 60s;

// the process of locality 2, known to the other two
std::atomic<int> frozen_pid(0);

///////////////////////////////////////////////////////////////////////////////
int get_pid()
{
    return static_cast<int>(::getpid());
}
HPX_PLAIN_ACTION(get_pid, get_pid_action)

void set_frozen(int const pid)
{
    frozen_pid.store(pid, std::memory_order_release);
}
HPX_PLAIN_ACTION(set_frozen, set_frozen_action)

void receive(std::vector<char> const&) {}
HPX_PLAIN_ACTION(receive, receive_action)

///////////////////////////////////////////////////////////////////////////////
// the state of a process, 'T' if it is stopped
char process_state(int const pid)
{
    // pid (command) state ...
    std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
    std::string line;
    std::getline(stat, line);
    std::size_t const end = line.rfind(')');
    return end == std::string::npos || end + 2 >= line.size() ? '?' :
                                                                line[end + 2];
}

bool freeze(int const pid)
{
    if (::kill(pid, SIGSTOP) != 0)
    {
        return false;
    }
    auto const deadline = std::chrono::steady_clock::now() + 10s;
    while (process_state(pid) != 'T')
    {
        if (std::chrono::steady_clock::now() > deadline)
        {
            return false;
        }
        hpx::this_thread::sleep_for(1ms);
    }
    return true;
}

///////////////////////////////////////////////////////////////////////////////
// on locality 1: whether it has stopped locality 2, and the parcels sent there
// that failed
std::atomic<bool> peer_stopped(false);
std::atomic<int> num_failed(0);

// called on whatever thread flushes the parcelport
void sent(std::error_code const& ec, hpx::parcelset::parcel const&)
{
    if (ec && num_failed.fetch_add(1) == 0)
    {
        ::kill(frozen_pid.load(std::memory_order_acquire), SIGCONT);
    }
}

void leave(hpx::id_type const& console, hpx::id_type const& peer)
{
    int const pid = hpx::async<get_pid_action>(peer).get();
    frozen_pid.store(pid, std::memory_order_release);

    bool const frozen = freeze(pid);
    HPX_TEST(frozen);
    peer_stopped.store(true);
    if (frozen)
    {
        std::vector<char> const data(std::size_t(1024) * 1024, 'x');
        for (int i = 0; i != 64; ++i)
        {
            hpx::post_cb<receive_action>(peer, &sent, data);
        }
    }

    hpx::async<set_frozen_action>(console, pid).get();
    hpx::disconnect();
}

///////////////////////////////////////////////////////////////////////////////
// on locality 0
void watch(hpx::id_type const& peer)
{
    auto const deadline = std::chrono::steady_clock::now() + test_deadline;
    while (frozen_pid.load(std::memory_order_acquire) == 0 &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(10ms);
    }
    int const pid = frozen_pid.load(std::memory_order_acquire);
    HPX_TEST_NEQ(pid, 0);

    hpx::future<int> answer = hpx::async<get_pid_action>(peer);
    bool const continued =
        answer.wait_until(deadline) == hpx::future_status::ready;
    HPX_TEST_MSG(continued, "locality 1 waits for the frozen locality");
    if (!continued && pid != 0)
    {
        // let the test end
        ::kill(pid, SIGCONT);
    }
    HPX_TEST_EQ(answer.get(), pid);
}

int hpx_main()
{
    std::uint32_t const here = hpx::get_locality_id();
    if (here > 1)
    {
        // may get here only after locality 1 has left
        return 0;
    }

    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    HPX_TEST_EQ(localities.size(), std::size_t(3));

    if (here == 1)
    {
        leave(localities[0], localities[2]);
        return 0;
    }

    watch(localities[2]);
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> cfg = {"hpx.run_hpx_main!=1"};
    for (char const* name : {"tcp", "mpi", "lci", "lcw", "gasnet", "openshmem"})
    {
        cfg.push_back(std::string("hpx.parcel.") + name +
            ".flush_timeout!=" + flush_timeout);
    }
    // These don't count the parcels they send immediately (the default), and
    // wouldn't report any as failed.
    for (char const* name : {"lci", "lcw"})
    {
        cfg.push_back(std::string("hpx.parcel.") + name + ".sendimm!=0");
    }

    hpx::init_params params;
    params.cfg = cfg;
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);

    if (peer_stopped.load())
    {
        // on locality 1
        HPX_TEST_NEQ(num_failed.load(), 0);
        if (num_failed.load() == 0)
        {
            // let the test end
            ::kill(frozen_pid.load(), SIGCONT);
        }
        std::cout << "parcels that failed: " << num_failed.load() << std::endl;
    }
    return hpx::util::report_errors();
}
#endif
