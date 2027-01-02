//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality that connects to a running application (runtime_mode::connect)
// is known to all other localities as soon as the AGAS root has registered it,
// which is before its thread manager runs. An action that needs a thread of
// its own and that reached it in between used to block the thread of the
// parcelport that received it until the thread manager ran (which could keep
// the locality from ever completing its registration), or, if the message
// held several parcels, to crash the locality while the thread was created
// (the queues of the scheduler are created by the worker threads once they
// start).
//
// This test looks up names in the symbol namespaces of all localities, as
// fast as it can, while it launches a connecting locality, and does so for
// several of them, one after the other. Every one of them has to come up, run
// actions, and exit cleanly. A locality that crashed or hangs never arrives at
// the latch its launch waits for: a worker that crashes ends before it, and a
// worker that hangs is terminated once the deadline of its launch has passed.

#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#include "early_parcels_connecting_locality.hpp"

namespace process = hpx::components::process;

// Looks up a name in the symbol namespace of the given locality, as the
// lookups of names stored there do (for instance the ones of the discovery of
// hpx::supervision). This is a plain action (it runs on a thread of its own)
// whose id every locality knows from its start: the ids of most other actions
// are assigned to a connecting locality only by the notification that
// completes its registration.
void lookup_name(hpx::id_type const& locality)
{
    hpx::id_type const service(
        hpx::naming::replace_locality_id(
            hpx::naming::gid_type(
                hpx::agas::symbol_ns_msb, hpx::agas::symbol_ns_lsb),
            hpx::naming::get_locality_id_from_id(locality)),
        hpx::id_type::management_type::unmanaged);

    hpx::post_cb<hpx::agas::server::symbol_namespace::resolve_action>(
        service, [](std::error_code const&, auto const&) {},
        std::string("/early_parcels_connecting_locality/unknown"));
}

// Sends lookups to all remote localities until stop is set. A locality is
// found by find_remote_localities as soon as it is registered with AGAS, so a
// connecting locality receives them also while it still starts.
std::size_t send_lookups(
    std::atomic<bool> const& stop, std::chrono::microseconds const interval)
{
    std::size_t sent = 0;
    while (!stop.load(std::memory_order_relaxed))
    {
        for (hpx::id_type const& id : hpx::find_remote_localities())
        {
            // A locality that failed can't be reached anymore: its errors
            // are reported by the launch that never finishes, not here, so
            // they are ignored (sending to it may also throw right away).
            try
            {
                lookup_name(id);
                ++sent;
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (hpx::exception const&)
            {
            }
        }

        // leave the parcelport the time to send them, a queue that grows
        // without bounds doesn't make the test better
        hpx::this_thread::sleep_for(interval);
    }
    return sent;
}

// Launches one connecting locality while lookups are sent to all localities,
// then lets it disconnect again. Returns false if it didn't come up.
//
// The lookups are sent by several threads at the same time: the parcelhandler
// then uses more than one connection to the connecting locality (up to
// hpx.parcel.max_connections_per_locality), whose messages are received by
// different threads of its parcelport, also while it handles the
// notification that completes its registration (notify_worker) and assigns
// the ids of its actions. A single sender mostly uses a single connection,
// whose messages are received one after the other. Each of them pauses
// 'senders' times as long between two rounds as a single one would: they send
// as many lookups as a single sender together, more would only make the
// connecting locality fall behind (which this test is not about).
bool launch_one(std::string const& exe, std::string const& threads,
    std::size_t const i, std::chrono::microseconds const interval,
    std::size_t const senders)
{
    std::atomic<bool> stop(false);
    std::chrono::microseconds const sender_interval =
        interval * static_cast<std::chrono::microseconds::rep>(senders);
    std::vector<hpx::future<std::size_t>> lookups;
    lookups.reserve(senders);

    // The lookups refer to 'stop' on this stack: if anything throws before
    // they were stopped (launching one of them, or the worker), they have to
    // end before 'stop' goes away. The guard exists before the first of them
    // is launched and waits for all launched so far. Waiting (not get())
    // leaves an exception of the lookups to the exception that is already
    // propagating.
    auto const stop_on_exit = hpx::experimental::scope_exit([&]() {
        stop.store(true, std::memory_order_relaxed);
        for (hpx::future<std::size_t> const& f : lookups)
        {
            if (f.valid())
            {
                f.wait();
            }
        }
    });

    for (std::size_t s = 0; s != senders; ++s)
    {
        lookups.push_back(hpx::async([&stop, sender_interval]() {
            return send_lookups(stop, sender_interval);
        }));
    }

    // (the flag publishes nothing, getting the futures orders the end of the
    // lookups with what follows)
    auto const stop_lookups = [&]() {
        stop.store(true, std::memory_order_relaxed);
        std::size_t sent = 0;
        for (hpx::future<std::size_t>& f : lookups)
        {
            sent += f.get();
        }
        return sent;
    };

    // The worker has to be terminated if it doesn't connect, so the test
    // needs its child before it has connected.
    process::child c = process::launch_connecting_locality(
        hpx::launch::async, exe, {threads}, {}, i);

    hpx::future<hpx::id_type> connected = c.locality();

    if (connected.wait_for(std::chrono::seconds(60)) ==
        hpx::future_status::timeout)
    {
        // The worker hangs: the application can't shut down anymore, as one
        // of its localities is missing. The worker is terminated, it would
        // otherwise outlive this test (and keep the output of the test open,
        // which ctest waits for).
        std::cerr << "worker " << i << " didn't connect within 60 s, it "
                  << "most likely hangs\n";
        c.terminate(hpx::launch::sync);
        connected.wait();    // ends with an error once the worker is gone
        stop_lookups();
        return false;
    }

    if (connected.has_exception())
    {
        // the worker ended (most likely crashed) before it connected
        std::cerr << "worker " << i << " ended before it connected: "
                  << hpx::get_error_what(connected.get_exception_ptr()) << "\n";
        stop_lookups();
        return false;
    }

    // Stop sending before the worker disconnects: this test is about the
    // start of a locality, not about its end.
    std::size_t const sent = stop_lookups();

    std::vector<hpx::id_type> const workers = hpx::find_remote_localities();
    HPX_TEST_EQ(workers.size(), static_cast<std::size_t>(1));

    // the worker runs actions of all kinds
    for (hpx::id_type const& id : workers)
    {
        hpx::async<ping_action>(id).get();
        HPX_TEST_EQ(hpx::async<get_pings_received_action>(id).get(),
            static_cast<std::size_t>(1));
        hpx::post<request_disconnect_action>(id);
    }

    std::cout << "worker " << i << ": " << sent << " lookups sent\n";

    HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 0);

    // a locality that disconnected is removed from AGAS, but that is not
    // synchronously reflected here
    for (std::size_t j = 0; j != 100; ++j)
    {
        if (hpx::find_remote_localities().empty())
            break;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    HPX_TEST(hpx::find_remote_localities().empty());

    return true;
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    std::string const exe = vm["launch"].as<std::string>();
    std::size_t const num_workers = vm["workers"].as<std::size_t>();
    std::string const threads =
        "--hpx:threads=" + std::to_string(vm["worker-threads"].as<int>());
    std::chrono::microseconds const interval(vm["interval"].as<int>());
    std::size_t const senders = vm.count("senders") != 0 ?
        vm["senders"].as<std::size_t>() :
        static_cast<std::size_t>(hpx::get_os_thread_count());

    for (std::size_t i = 0; i != num_workers; ++i)
    {
        if (!launch_one(exe, threads, i, interval, senders))
        {
            // the application can't shut down anymore
            HPX_TEST(false);
            hpx::util::report_errors();
            std::_Exit(EXIT_FAILURE);
        }
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using hpx::program_options::options_description;
    using hpx::program_options::value;

    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("launch", value<std::string>()->required(),
        "worker executable to launch as a connecting locality")
        ("workers", value<std::size_t>()->default_value(16),
        "number of connecting localities to launch, one after the other")
        ("worker-threads", value<int>()->default_value(4),
        "number of worker threads of each connecting locality")
        ("interval", value<int>()->default_value(100),
        "pause between two rounds of lookups sent to all localities (in us), "
        "of all senders together")
        ("senders", value<std::size_t>(),
        "number of threads that send lookups at the same time (default: the "
        "number of worker threads of this locality)")
    ;
    // clang-format on

    std::vector<std::string> const cfg = {
        "hpx.expect_connecting_localities!=1"};

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);

    return hpx::util::report_errors();
}
