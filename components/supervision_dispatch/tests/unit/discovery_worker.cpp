//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper for the discovery_auto_join and discovery_lost_locality tests, which
// launch this executable as additional localities with
// process::launch_connecting_locality(). Options:
//   --discovery=all|none|root  the discovery policy of the worker's init()
//                              (root: only locality 0)
//   --init=now|later|never     when the worker calls init(): right away, once
//                              the test calls start_supervision_action, or
//                              not at all
// The worker finalizes supervision and disconnects once the test calls
// leave_action, unless the test makes it crash before.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/runtime_distributed.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "discovery_worker_actions.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>

namespace {

    // when the worker started, for progress() below
    std::chrono::steady_clock::time_point const worker_start =
        std::chrono::steady_clock::now();

    double seconds_since_start()
    {
        return std::chrono::duration<double>(
            std::chrono::steady_clock::now() - worker_start)
            .count();
    }

    // Writes a line that says how far the worker got, with its locality id
    // and the seconds since it started. The worker inherits the output of the
    // test that launched it, so these lines show up among those of the test
    // (see progress() in discovery_lost_locality.cpp).
    void progress(std::uint32_t const locality, char const* what)
    {
        hpx::util::format_to(std::cerr, "discovery_worker {}: {:.1f} s: {}",
            locality, seconds_since_start(), what)
            << std::endl;
    }

    // waits until the given flag is set
    void wait_for(std::atomic<bool> const& flag)
    {
        while (!flag.load())
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    hpx::supervision::discovery_policy make_policy(std::string const& name)
    {
        if (name == "none")
        {
            return hpx::supervision::discovery_policy::none();
        }
        if (name == "root")
        {
            return hpx::supervision::discovery_policy::only(
                {hpx::find_root_locality()});
        }
        return hpx::supervision::discovery_policy::all();
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);

    hpx::supervision::init_params const params{
        .discovery = make_policy(vm["discovery"].as<std::string>()),
        .discovery_timeout = std::chrono::seconds(10)};

    std::string const when = vm["init"].as<std::string>();
    if (when == "later")
    {
        // leave_action ends the wait as well, a worker may be told to leave
        // without ever being told to start
        while (!start_requested.load() && !leave_requested.load())
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    std::uint32_t const here = hpx::get_locality_id();
    if (when == "now" || (when == "later" && start_requested.load()))
    {
        hpx::supervision::init(hpx::launch::sync, params);
        progress(here, "supervision is initialized");
    }

    wait_for(leave_requested);
    progress(here, "told to leave");

    // a no-op if init() was never called
    hpx::supervision::finalize();
    progress(here, "supervision is finalized, disconnecting");
    return hpx::disconnect();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("discovery", value<std::string>()->default_value("all"),
        "the discovery policy of init(): all, none, or root")("init",
        value<std::string>()->default_value("now"),
        "when to call init(): now, later, or never");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.mode = hpx::runtime_mode::connect;

    int const result = hpx::init(argc, argv, init_args);
    hpx::util::format_to(std::cerr,
        "discovery_worker: {:.1f} s: the runtime has stopped ({})",
        seconds_since_start(), result)
        << std::endl;
    return result;
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
