//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper for the root_locality_failed test, which launches this executable as
// a connecting locality. It joins locality 0 under supervision and reacts to
// locality 0 failing as the scenario (--scenario) asks for. Its exit code
// tells the test what happened (see root_locality_failed_actions.hpp):
//
//   handler              sets a handler after hpx::supervision::init(),
//                        which checks what it is called with and ends the
//                        process with handler_exit_code (or
//                        wrong_handler_exit_code)
//   handler_before_init  the same, with the handler set in main(), before
//                        the runtime is started
//   handler_returns      sets a handler that returns, then checks that the
//                        process keeps running and the handler is called
//                        only once (handler_returned_exit_code or
//                        wrong_return_exit_code)
//   default              sets no handler: the process ends with
//                        hpx::supervision::root_locality_failed_exit_code
//   default_flushes      the same, with output buffered by std::cout, and a
//                        std::cerr that throws on every write: the default
//                        handler still has to flush std::cout, see
//                        prepare_flush_check()
//   leave                leaves supervision once locality 0 asks for it, and
//                        then the application (hpx::disconnect()), exit
//                        code 0
//   stay                 stays until locality 0 ends the application,
//                        leaving supervision in a pre-shutdown function, as
//                        an application has to
//
// Once hpx::init() returns, it writes its result to the file given with
// --result-file, for the scenarios in which locality 0 ends before the
// worker, so that it can't ask for the exit code.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "root_locality_failed_actions.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <ios>
#include <iostream>
#include <optional>
#include <string>

namespace {

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds deadline{120};

    // Whether no handler was set before the test's own, as reported by
    // set_root_locality_failed_handler().
    std::atomic<bool> no_handler_before{false};

    // Ends the process with an exit code that tells whether the handler was
    // called as documented: for locality 0, with event::failed, on an HPX
    // thread, while supervision is still active and the runtime still runs.
    void exit_from_handler(hpx::supervision::lifecycle_state const& state)
    {
        bool const right = no_handler_before.load(std::memory_order_relaxed) &&
            hpx::naming::get_locality_id_from_id(state.actor) == 0 &&
            state.last_event == hpx::supervision::event::failed &&
            hpx::threads::get_self_ptr() != nullptr &&
            hpx::supervision::is_initialized() && hpx::is_running();

        std::_Exit(right ? handler_exit_code : wrong_handler_exit_code);
    }

    void set_exiting_handler()
    {
        // Relaxed: it is published by worker_scenario_ready (release), which
        // locality 0 waits for before it lets failure detection call the
        // handler
        no_handler_before.store(
            !hpx::supervision::set_root_locality_failed_handler(
                &exit_from_handler),
            std::memory_order_relaxed);
    }

    // The scenario handler_returns: the handler returns, after which nothing
    // else may happen, in particular the process must not end.
    std::atomic<int> handler_calls{0};

    [[noreturn]] void check_returning_handler()
    {
        auto const until = std::chrono::steady_clock::now() + deadline;
        while (handler_calls.load(std::memory_order_relaxed) == 0 &&
            std::chrono::steady_clock::now() < until)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        // Long enough for the default handler to have ended the process if
        // it had been called after the handler, or for a second call.
        hpx::this_thread::sleep_for(detection_window);

        std::_Exit(handler_calls.load(std::memory_order_relaxed) == 1 ?
                handler_returned_exit_code :
                wrong_return_exit_code);
    }

    // The scenario default_flushes: std::cout writes to the file the test
    // checks (see flush_check_file()) through a buffer of its own, which only
    // std::cout.flush() writes out: neither std::fflush() nor
    // std::quick_exit() reach it. The text written to it stays in that
    // buffer, it is much smaller than the buffer. std::cerr is broken and
    // throws on every write, as the default handler writes to it before it
    // flushes the streams: a failing write must not keep it from flushing
    // the others.
    void prepare_flush_check(std::string const& result_file)
    {
        // Never destroyed: std::cout still uses it while the process ends,
        // also if it ends normally (if the test fails).
        auto* const buffer = new std::filebuf;
        if (!buffer->open(
                flush_check_file(result_file), std::ios::out | std::ios::trunc))
        {
            std::_Exit(wrong_handler_exit_code);
        }
        std::cout.rdbuf(buffer);
        std::cout << flush_check_text;

        // Setting the mask of a stream that is bad already throws right
        // away, every write afterwards throws as well.
        std::cerr.setstate(std::ios::badbit);
        try
        {
            std::cerr.exceptions(std::ios::badbit);
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
        catch (std::ios::failure const&)
        {
            // expected, see above
        }
    }

    // Leaves supervision once locality 0 asks for it, the locality stays
    // connected to the application. Every locality has to leave supervision
    // before the application ends: the termination detection that
    // hpx::finalize() runs on locality 0 first waits for all localities to
    // run out of work, and supervision's background loops are work that
    // never runs out.
    void leave_supervision_on_request()
    {
        auto const until = std::chrono::steady_clock::now() + deadline;
        while (!leave_requested.load(std::memory_order_relaxed) &&
            std::chrono::steady_clock::now() < until)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        hpx::supervision::finalize();
        // release: publishes that supervision was left (see
        // worker_left_supervision())
        left_supervision.store(true, std::memory_order_release);
    }

    // The scenario leave: leave supervision once locality 0 asks for it, and
    // stay connected for longer than failure detection would need to find
    // locality 0 failed, as locality 0 goes silent meanwhile. Then leave the
    // application.
    int leave()
    {
        leave_supervision_on_request();

        hpx::this_thread::sleep_for(detection_window);

        return hpx::disconnect();
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    std::string const scenario = vm["scenario"].as<std::string>();

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);

    // joins locality 0, which called init() before launching this locality
    hpx::supervision::init(hpx::launch::sync);

    if (scenario == "handler")
    {
        set_exiting_handler();
    }
    else if (scenario == "default_flushes")
    {
        prepare_flush_check(vm["result-file"].as<std::string>());
    }
    else if (scenario == "handler_returns" || scenario == "stale_epoch")
    {
        hpx::supervision::set_root_locality_failed_handler(
            [](hpx::supervision::lifecycle_state const&) {
                // a counter, it publishes nothing
                handler_calls.fetch_add(1, std::memory_order_relaxed);
            });
    }

    // The scenario is set up: locality 0 may vanish now (it waits for this,
    // see worker_watches_root())
    // release: publishes the scenario's setup (its handler, and
    // no_handler_before) to worker_watches_root()
    worker_scenario_ready.store(true, std::memory_order_release);

    if (scenario == "stale_epoch")
    {
        // The parent must have discovered us before this process can exit.
        auto const until = std::chrono::steady_clock::now() + deadline;
        while (!leave_requested.load(std::memory_order_relaxed))
        {
            if (std::chrono::steady_clock::now() >= until)
                std::_Exit(wrong_handler_exit_code);
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        auto const root = hpx::naming::get_id_from_locality_id(0);
        auto const epoch = hpx::supervision::query_state(root).epoch;
        auto stale = hpx::supervision::detail::make_root_failure_notification(
            root, epoch + 1, std::nullopt);
        auto matching =
            hpx::supervision::detail::make_root_failure_notification(
                root, epoch, std::nullopt);
        // Deliver both tasks against the same failed shadow, stale first.
        auto const result =
            hpx::supervision::get_supervision_manager().publish_event_tracked(
                root, hpx::supervision::event::failed, epoch);
        if (!stale || !matching ||
            result.result != hpx::supervision::publish_result::applied)
            std::_Exit(wrong_handler_exit_code);
        (*stale)();
        if (handler_calls.load(std::memory_order_relaxed) != 0)
            std::_Exit(wrong_handler_exit_code);
        (*matching)();
        std::_Exit(handler_calls.load(std::memory_order_relaxed) == 1 ?
                handler_returned_exit_code :
                wrong_handler_exit_code);
    }

    if (scenario == "handler_returns")
    {
        check_returning_handler();
    }
    else if (scenario == "leave")
    {
        return leave();
    }

    // Stays connected until it is ended, or until locality 0 asks it to leave
    // supervision, and then ends the application.
    leave_supervision_on_request();
    return 0;
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("scenario", value<std::string>()->required(),
        "what to do once locality 0 fails")("result-file",
        value<std::string>()->default_value(""),
        "the file to write the result of hpx::init() to");

    // Setting the handler before the runtime is started has to work as well.
    if (find_option(argc, argv, "--scenario") == "handler_before_init")
    {
        set_exiting_handler();
    }

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.mode = hpx::runtime_mode::connect;

    int const result = hpx::init(argc, argv, init_args);

    if (std::string const file = find_option(argc, argv, "--result-file");
        !file.empty())
    {
        std::ofstream(file) << result << "\n";
    }
    return result;
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
