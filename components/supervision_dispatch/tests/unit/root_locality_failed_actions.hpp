//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// What the root_locality_failed test (locality 0) and the worker it launches
// share: timing, exit codes, and the actions locality 0 calls on the worker.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <string>

#if defined(__linux__)
#include <unistd.h>
#endif

// Both sides use this failure detection timeout, as the heartbeat of each side
// depends on it (see set_failure_detection_poll_timeout_for_testing()).
inline constexpr std::chrono::milliseconds test_poll_timeout{2000};

// Failure detection finds a silent peer within about two poll timeouts (one
// for the wait for a terminal event, one for the grace windows after it).
// Waiting for this long without the worker ending shows that it was not
// going to.
inline constexpr std::chrono::milliseconds detection_window =
    5 * test_poll_timeout;

// The exit codes of the worker, besides 0 and
// hpx::supervision::root_locality_failed_exit_code.
inline constexpr int handler_exit_code = 42;             // handler called right
inline constexpr int wrong_handler_exit_code = 43;       // handler called wrong
inline constexpr int handler_returned_exit_code = 44;    // returned, once
inline constexpr int wrong_return_exit_code = 45;        // returned, not once

// The scenario default_flushes: the worker writes this to std::cout, which it
// redirects to the file flush_check_file() returns for the result file it is
// given. The default handler has to flush it there before the process ends.
inline constexpr char const* flush_check_text = "worker output before exit";

inline std::string flush_check_file(std::string const& result_file)
{
    return result_file + ".out";
}

// Returns the value of the command line option `name`, or an empty string.
// Used before (and after) the runtime is there to parse the command line, so
// it accepts the value in both forms the runtime's command line parser
// accepts, `name=value` and `name value`: main() and hpx_main() have to see
// the same value (the scenario crash, for instance, runs only if main() sees
// it).
inline std::string find_option(int argc, char* argv[], char const* name)
{
    std::size_t const len = std::strlen(name);
    for (int i = 1; i < argc; ++i)
    {
        if (std::strncmp(argv[i], name, len) != 0)
        {
            continue;
        }
        if (argv[i][len] == '=')
        {
            return argv[i] + len + 1;
        }
        if (argv[i][len] == '\0' && i + 1 < argc)
        {
            return argv[i + 1];
        }
    }
    return {};
}

// Returns whether locality 0 is among the peers the failure detection of the
// worker probes, i.e. whether supervision is active there and watches
// locality 0.
inline bool worker_probes_root()
{
    if (!hpx::is_running() || !hpx::supervision::is_initialized())
    {
        return false;
    }

    auto const peers = hpx::supervision::testing::local_snapshot_peers();
    return std::ranges::any_of(peers, [](auto const& peer) {
        return hpx::naming::get_locality_id_from_id(peer.peer_locality) == 0;
    });
}
HPX_PLAIN_ACTION(worker_probes_root, worker_probes_root_action)

// Set by the worker once it has set up its scenario (in particular, set its
// handler): failure detection must not find locality 0 failed before, so
// locality 0 waits for it, see worker_watches_root().
inline std::atomic<bool> worker_scenario_ready{false};

// Returns whether the worker watches locality 0, and is ready for locality 0
// to vanish: it has set up its scenario, and probes locality 0.
inline bool worker_watches_root()
{
    return worker_scenario_ready.load(std::memory_order_acquire) &&
        worker_probes_root();
}
HPX_PLAIN_ACTION(worker_watches_root, worker_watches_root_action)

// Returns whether the runtime of the worker is still running.
inline bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// For the scenario "leave": locality 0 asks the worker to leave supervision,
// and waits for it to have done so.
inline std::atomic<bool> leave_requested{false};
inline std::atomic<bool> left_supervision{false};

inline void request_leave()
{
    // a flag that publishes nothing else
    leave_requested.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(request_leave, request_leave_action)

inline bool worker_left_supervision()
{
    return left_supervision.load(std::memory_order_acquire);
}
HPX_PLAIN_ACTION(worker_left_supervision, worker_left_supervision_action)

#if defined(__linux__)
// For the scenario "crash": the process id of the worker, so that the test can
// collect its exit code once locality 0 has ended.
inline int worker_pid()
{
    return static_cast<int>(::getpid());
}
HPX_PLAIN_ACTION(worker_pid, worker_pid_action)
#endif
