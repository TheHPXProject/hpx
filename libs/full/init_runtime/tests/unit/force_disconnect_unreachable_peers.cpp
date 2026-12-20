//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::force_disconnect(a) has to complete although other localities can't be
// reached anymore and were not disconnected yet. Disconnecting a tells every
// other locality to drop it from its connection caches, and waits until each
// of them got that request.
//
// Three worker localities are launched (see force_disconnect_worker.cpp). The
// process of the second one ends without telling anybody (connecting to it
// fails), the process of the third one is stopped (it stays connected, but
// never acknowledges anything it is sent, like a locality that hangs or whose
// network was cut), and calls waiting for it take all connections to it. Then
// the first one is disconnected, after that the other two. All of these calls
// have to return in bounded time, and so does shutting down afterwards.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// The actions invoked on the workers, see force_disconnect_worker.cpp.
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// Ends the process of the locality it runs on without telling anybody.
std::uint32_t exit_locality()
{
    std::_Exit(0);
}
HPX_PLAIN_ACTION(exit_locality, exit_locality_action)

// Stops the process of the locality it runs on (see
// force_disconnect_worker.cpp).
void freeze_locality()
{
#if !defined(HPX_WINDOWS)
    std::raise(SIGSTOP);
#endif
}
HPX_PLAIN_ACTION(freeze_locality, freeze_locality_action)

namespace {

    // A disconnect waits up to 5 s for the disconnected locality to confirm
    // it was told, and up to 5 s for the other localities to confirm they got
    // the request to drop their connections to it; everything else takes
    // milliseconds. Generous, for loaded CI machines.
    constexpr std::chrono::seconds disconnect_deadline{60};

    // How long a locality that answers takes at most to answer a ping.
    constexpr std::chrono::seconds ping_timeout{2};

    // The workers whose processes may still run. A test that fails ends
    // them before it ends itself: a stopped process, or one that wasn't
    // disconnected, doesn't end with the test.
    std::vector<process::child*> running_workers;

    // Reports a failure the test can't continue after, ends the workers that
    // may still run, and then this process right away: its runtime couldn't
    // shut down, as it would try to reach these workers.
    [[noreturn]] void fail_now(std::string const& what)
    {
        std::cerr << "force_disconnect_unreachable_peers: " << what
                  << std::endl;
        for (process::child* worker : running_workers)
        {
            // wait() doesn't rethrow an error, unlike get()
            worker->terminate().wait();
        }
        std::_Exit(1);
    }

    // Waits until the process of a worker has exited, for a limited time
    // only, and then returns its exit code
    int exited_in_time(process::child& worker, char const* what)
    {
        hpx::future<int> exited = worker.wait_for_exit();
        if (exited.wait_for(disconnect_deadline) != hpx::future_status::ready)
        {
            fail_now(std::string(what) + " did not exit within " +
                std::to_string(disconnect_deadline.count()) + " s");
        }

        std::erase(running_workers, &worker);
        return exited.get();
    }

    // Launches a worker and returns it together with the locality it
    // registered as.
    std::pair<process::child, hpx::id_type> launch_worker(
        fs::path const& exe, std::uint64_t const spawn_id)
    {
        std::unordered_set<hpx::id_type> before;
        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            before.insert(id);
        }

        // launch_connecting_locality returns only once the worker has
        // connected, and it doesn't notice a worker that exits before that:
        // it would wait forever. A worker that keeps running without
        // connecting couldn't be ended either, as its handle is returned only
        // after it connected. So the steps launch_connecting_locality takes
        // are taken here one by one: the worker is started without waiting
        // for it, and is listed among the workers fail_now ends while the
        // test waits for it to connect, which is bounded. The wait used here
        // (the one of a launch on another host) also notices a worker that
        // exits early.
        //
        // Temporary: the steps are internal functions of the process
        // component. They go once launch_connecting_locality can return the
        // worker before it has connected.
        process::detail::connecting_locality_launch const launch =
            process::detail::prepare_connecting_locality(
                fs::to_string(exe), {"--hpx:threads=1"}, {}, spawn_id);

        // The name the worker sends its id to is held from before the worker
        // starts, as launch_connecting_locality does (see startup_name).
        process::detail::startup_name startup(launch.latch);

        // clang-format off
        process::child worker = process::execute(hpx::find_here(),
            process::run_exe(launch.executable),
            process::set_args(launch.args),
            process::set_env(launch.env),
            process::start_in_dir(launch.directory),
            process::throw_on_error());
        // clang-format on
        worker.wait();
        running_workers.push_back(&worker);

        // On a thread of its own, so that the wait can be bounded. On timeout
        // the thread that waits is abandoned: the process ends right away.
        hpx::future<process::child> connected = hpx::async([&worker, &startup] {
            return process::detail::wait_for_connecting_locality(
                worker, startup);
        });
        if (connected.wait_for(disconnect_deadline) !=
            hpx::future_status::ready)
        {
            fail_now("worker " + std::to_string(spawn_id) +
                " did not connect within " +
                std::to_string(disconnect_deadline.count()) + " s");
        }

        // The caller lists the worker it is returned (this local object goes
        // away). A worker that exited before it connected makes the launch
        // fail: the test fails then, and fail_now ends the workers launched
        // before (this one has exited already).
        std::erase(running_workers, &worker);
        try
        {
            connected.get();
        }
        catch (std::exception const& e)
        {
            fail_now("worker " + std::to_string(spawn_id) +
                " did not connect: " + e.what());
        }
        HPX_TEST(worker);

        hpx::id_type new_locality;
        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            if (!before.contains(id))
            {
                new_locality = id;
                break;
            }
        }
        HPX_TEST(new_locality);
        if (new_locality)
        {
            HPX_TEST(hpx::async<worker_is_running_action>(new_locality).get());
        }
        return std::make_pair(HPX_MOVE(worker), new_locality);
    }

    // Disconnects locality, and checks that this returned in time, and
    // succeeded. A call that doesn't return can't be cancelled: the test then
    // ends the process right away, as the runtime couldn't shut down either.
    // So does a call that failed: the worker then wasn't told to exit, and
    // waiting for it would never end.
    void disconnect_in_time(hpx::id_type const& locality, char const* what)
    {
        std::cout << "disconnecting " << what << std::endl;

        hpx::future<int> disconnected = hpx::async([locality] {
            hpx::error_code ec(hpx::throwmode::lightweight);
            int const result = hpx::force_disconnect(locality, ec);
            return ec ? -1 : result;
        });

        if (disconnected.wait_for(disconnect_deadline) !=
            hpx::future_status::ready)
        {
            fail_now(std::string("disconnecting ") + what +
                " did not return within " +
                std::to_string(disconnect_deadline.count()) + " s");
        }

        if (int const result = disconnected.get(); result != 0)
        {
            fail_now(std::string("disconnecting ") + what +
                " failed: " + std::to_string(result));
        }
    }

    // Stops the process of locality, and waits until it doesn't answer
    // anymore. Then occupies all connections to it, like the calls of an
    // application do that are still waiting for it: a request to it that is
    // sent later has to wait for a connection, forever. Returns whether it
    // stopped answering.
    bool freeze(hpx::id_type const& locality)
    {
        hpx::post<freeze_locality_action>(locality);

        // A ping that was answered may have overtaken the request to stop.
        // The pings that are never answered are left behind.
        bool frozen = false;
        auto const deadline =
            std::chrono::steady_clock::now() + disconnect_deadline;
        while (!frozen && std::chrono::steady_clock::now() < deadline)
        {
            hpx::future<bool> ping =
                hpx::async<worker_is_running_action>(locality);
            frozen = ping.wait_for(ping_timeout) != hpx::future_status::ready;
        }

        // Each message sent keeps its connection until the locality
        // acknowledges it, which it never does. The test uses TCP: its
        // limit is the one the TCP parcelport reads, with the same default
        // (see parcelport_impl::max_connections_per_loc).
        std::size_t const max_connections = std::stoul(
            hpx::get_config_entry("hpx.parcel.tcp.max_connections_per_locality",
                std::to_string(HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY)));
        for (std::size_t i = 0; i <= max_connections; ++i)
        {
            hpx::post<worker_is_running_action>(locality);
        }

        return frozen;
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    // enable fault tolerance
    hpx::get_config().tolerate_node_faults(true);

    fs::path exe = hpx::util::find_prefix();
    exe /= "bin";
    exe /= "force_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    auto [live_worker, live] = launch_worker(exe, 1);
    running_workers.push_back(&live_worker);
    auto [dead_worker, dead] = launch_worker(exe, 2);
    running_workers.push_back(&dead_worker);

    // A process can be stopped like this on POSIX systems only.
#if !defined(HPX_WINDOWS)
    auto [frozen_worker, frozen] = launch_worker(exe, 3);
    running_workers.push_back(&frozen_worker);
#else
    process::child frozen_worker;
    hpx::id_type frozen;
#endif

    if (live && dead)
    {
        // The second worker dies without telling anybody.
        hpx::post<exit_locality_action>(dead);
        HPX_TEST_EQ(exited_in_time(dead_worker, "the dead locality"), 0);

        // The third one stops answering.
        if (frozen)
        {
            HPX_TEST(freeze(frozen));
        }

        // Disconnecting the live one notifies the others as well.
        disconnect_in_time(live, "the live locality");
        HPX_TEST_EQ(exited_in_time(live_worker, "the live locality"), 0);

        // The stopped process can only be killed. After that, disconnecting
        // it, and the dead one, doesn't need anybody's answer.
        if (frozen)
        {
            frozen_worker.terminate(hpx::launch::sync);
            exited_in_time(frozen_worker, "the frozen locality");
            disconnect_in_time(frozen, "the frozen locality");
        }
        disconnect_in_time(dead, "the dead locality");
    }
    else
    {
        // A worker that didn't start can't be disconnected either
        fail_now("the workers didn't start");
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("launch,l", value<std::string>(),
         "the process that will be launched and which connects back");
    // clang-format on

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
