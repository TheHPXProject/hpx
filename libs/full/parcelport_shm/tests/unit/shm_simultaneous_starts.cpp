//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Many applications of two localities each, all started at the same moment:
// the two localities of an application make the directory of its slots and
// greet each other at the same time. Each round starts a number of them, the
// localities call each other over the shared-memory parcelport, and all end
// on their own. The localities are child processes of this one, the same
// program, started as hpxrun.py would start them with a port of their own.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <ranges>
#include <string>
#include <thread>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

namespace {

    constexpr std::size_t rounds = 10;
    constexpr std::size_t applications = 4;

    // a round that takes longer than this has hung
    constexpr auto round_timeout = std::chrono::seconds(120);

    // set in the environment of the localities this program starts
    constexpr char const* locality_variable = "HPX_SHM_SIMULTANEOUS_STARTS";

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
    // the parcels this locality has sent over shm: with them counted, the
    // test sees that its parcels didn't go over TCP
    std::int64_t shm_parcels_sent()
    {
        return hpx::parcelset::get_parcel_handler().get_parcel_send_count(
            "shm", false);
    }

    // A send is counted once it has been published: its answer may arrive
    // first. Waits up to 10 s for the count.
    bool shm_parcels_sent_reach(std::int64_t const count)
    {
        auto const until =
            std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (shm_parcels_sent() < count)
        {
            if (std::chrono::steady_clock::now() > until)
            {
                return false;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }
#endif
}    // namespace

std::uint32_t where()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(where, where_action)

// a locality of one of the applications
int hpx_main()
{
    // the shared-memory parcelport runs
    HPX_TEST_EQ(
        hpx::get_config_entry("hpx.parcel.shm.enable", "1"), std::string("1"));

    std::vector<hpx::id_type> const others = hpx::find_remote_localities();
    HPX_TEST_EQ(others.size(), static_cast<std::size_t>(1));
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
    std::int64_t const sent_before = shm_parcels_sent();
#endif
    std::ranges::for_each(others, [](hpx::id_type const& other) {
        HPX_TEST_EQ(hpx::async<where_action>(other).get(),
            hpx::naming::get_locality_id_from_id(other));
    });
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
    HPX_TEST(shm_parcels_sent_reach(
        sent_before + static_cast<std::int64_t>(others.size())));
#endif
    return hpx::finalize();
}

namespace {

    // Starts a locality once all write ends of the pipe start are closed,
    // so that all start at the same moment. Its exit code is 0 only if its
    // tests have passed. -1 if it couldn't be started.
    pid_t start_locality(int const (&start)[2], std::size_t const locality,
        std::uint16_t const port)
    {
        pid_t const pid = ::fork();
        if (pid != 0)
        {
            return pid;
        }

        ::close(start[1]);
        char c = 0;
        [[maybe_unused]] ssize_t const got = ::read(start[0], &c, 1);
        ::close(start[0]);

        // not tasks of a batch system, also where this test is one
        std::vector<std::string> args = {"/proc/self/exe",
            "--hpx:ignore-batch-env", "--hpx:threads=2",
            hpx::util::format("--hpx:hpx=127.0.0.1:{}", port + locality),
            hpx::util::format("--hpx:agas=127.0.0.1:{}", port)};
        if (locality == 0)
        {
            args.emplace_back("--hpx:localities=2");
        }
        else
        {
            args.emplace_back("--hpx:worker");
        }
        std::vector<char*> argv(args.size() + 1, nullptr);
        std::ranges::transform(
            args, argv.begin(), [](std::string& arg) { return arg.data(); });

        ::setenv(locality_variable, "1", 1);
        ::execv("/proc/self/exe", argv.data());
        std::_Exit(127);
    }

    // waits for the localities, kills them all once the round takes too long;
    // returns the number of localities that haven't passed
    std::size_t wait_for(std::vector<pid_t> const& pids)
    {
        auto const until = std::chrono::steady_clock::now() + round_timeout;
        auto const indices =
            std::views::iota(static_cast<std::size_t>(0), pids.size());
        std::vector<int> status(pids.size(), -1);
        std::vector<bool> done(pids.size(), false);
        bool killed = false;
        while (!std::ranges::all_of(done, [](bool const d) { return d; }))
        {
            if (!killed && std::chrono::steady_clock::now() > until)
            {
                hpx::util::format_to(
                    std::cerr, "the round takes too long, killing it\n");
                // only those not reaped yet: the pid of one that is may
                // belong to another process by now
                std::ranges::for_each(indices, [&](std::size_t const i) {
                    if (!done[i])
                    {
                        ::kill(pids[i], SIGKILL);
                    }
                });
                killed = true;
            }
            std::ranges::for_each(indices, [&](std::size_t const i) {
                if (!done[i] && ::waitpid(pids[i], &status[i], WNOHANG) != 0)
                {
                    done[i] = true;
                }
            });
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return static_cast<std::size_t>(std::ranges::count_if(status,
            [](int const s) { return !WIFEXITED(s) || WEXITSTATUS(s) != 0; }));
    }

    void run_round(std::size_t const round, std::uint16_t const base_port)
    {
        int start[2] = {-1, -1};
        if (::pipe(start) != 0)
        {
            std::perror("pipe");
            std::exit(1);
        }

        std::vector<pid_t> pids;
        std::ranges::for_each(
            std::views::iota(static_cast<std::size_t>(0), applications),
            [&](std::size_t const app) {
                auto const port = static_cast<std::uint16_t>(
                    base_port + 2 * (round * applications + app));
                pids.push_back(start_locality(start, 0, port));
                pids.push_back(start_locality(start, 1, port));
            });

        // A locality that couldn't be started: the others, still waiting for
        // the start, are killed before it (-1 would make kill signal all
        // processes of this user).
        if (std::ranges::any_of(pids, [](pid_t const pid) { return pid < 0; }))
        {
            std::perror("fork");
            std::ranges::for_each(pids, [](pid_t const pid) {
                if (pid > 0)
                {
                    ::kill(pid, SIGKILL);
                    ::waitpid(pid, nullptr, 0);
                }
            });
            ::close(start[0]);
            ::close(start[1]);
            HPX_TEST_MSG(false,
                "round " + std::to_string(round) +
                    ": not all localities could be started");
            return;
        }
        ::close(start[0]);
        ::close(start[1]);    // all start now

        std::size_t const failed = wait_for(pids);
        HPX_TEST_EQ(failed, static_cast<std::size_t>(0));
        if (failed != 0)
        {
            hpx::util::format_to(std::cerr,
                "round {}: {} of {} localities failed\n", round, failed,
                pids.size());
        }
    }
}    // namespace

int main(int argc, char* argv[])
{
    if (std::getenv(locality_variable) != nullptr)
    {
        HPX_TEST_EQ(hpx::init(argc, argv), 0);
        return hpx::util::report_errors();
    }

    // ports of their own for each run of this test
    auto const base_port =
        static_cast<std::uint16_t>(20000 + (::getpid() % 200) * 200);
    std::ranges::for_each(std::views::iota(static_cast<std::size_t>(0), rounds),
        [&](std::size_t const round) { run_round(round, base_port); });
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
