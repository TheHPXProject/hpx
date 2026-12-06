//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// Bounded reproducer for H-B: early report_error during the
// runtime_distributed constructor (Addresses #8278 investigation only).
// Expected RED on master under --repro-mode=inject (hang).
// Opt-in: -DHPX_WITH_STARTUP_REPRO_TESTS=ON. Not a fix for #8278.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_DEBUG)
#include <hpx/parcelset/detail/startup_failure_injection.hpp>
#endif

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/types.h>
#include <unistd.h>
#endif

namespace
{
    std::string repro_mode = "inject";    // inject | off | control
    std::uint32_t current_node = static_cast<std::uint32_t>(-1);
    bool hpx_main_entered = false;
    std::atomic<bool> watchdog_armed{true};

    int exit_with(char const* verdict, int code)
    {
        std::fprintf(stderr, "REPRO-RESULT: %s\n", verdict);
        std::fflush(stderr);
        return code;
    }

    void best_effort_stacks()
    {
#if defined(__linux__)
        char cmd[160];
        int const pid = static_cast<int>(::getpid());
        std::fprintf(stderr, "REPRO-STACKS: pid=%d node=%u\n", pid,
            current_node);
        std::snprintf(cmd, sizeof(cmd),
            "timeout 20 gdb -p %d -batch -ex \"thread apply all bt\" >&2", pid);
        int const rc = std::system(cmd);
        if (rc != 0)
        {
            std::fprintf(stderr,
                "REPRO-STACKS: unavailable reason=gdb-or-timeout rc=%d\n", rc);
        }
        std::fflush(stderr);
#else
        std::fprintf(stderr, "REPRO-STACKS: unavailable reason=non-linux\n");
        std::fflush(stderr);
#endif
    }

    void watchdog_main(std::uint64_t const seconds, bool const control)
    {
        std::this_thread::sleep_for(std::chrono::seconds(seconds));
        if (!watchdog_armed.load())
        {
            return;
        }
        if (control)
        {
            std::fprintf(stderr,
                "CONTROL-RESULT: SPIN-ONLY-HANG-OBSERVED node=%u\n",
                current_node);
            std::fflush(stderr);
            std::_Exit(0);
        }
        std::fprintf(stderr,
            "REPRO-RESULT: HANG node=%u hpx::init did not return in %llu s\n",
            current_node, static_cast<unsigned long long>(seconds));
        std::fflush(stderr);
        best_effort_stacks();
        std::_Exit(86);
    }

    bool injection_has_fired()
    {
#if defined(HPX_DEBUG)
        return hpx::parcelset::detail::injection_has_fired();
#else
        return false;
#endif
    }
}    // namespace

int hpx_main()
{
    hpx_main_entered = true;
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    namespace po = hpx::program_options;
    po::options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("repro-mode",
        po::value<std::string>()->default_value("inject"),
        "inject | off | control");

    po::variables_map vm;
    po::store(po::command_line_parser(argc, argv)
                  .options(desc_commandline)
                  .allow_unregistered()
                  .run(),
        vm);
    po::notify(vm);

    repro_mode = vm["repro-mode"].as<std::string>();

    bool ini_arg_seen = false;
    for (int i = 1; i < argc; ++i)
    {
        std::string const arg = argv[i];
        if (arg.rfind("--hpx:node=", 0) == 0)
        {
            current_node =
                static_cast<std::uint32_t>(std::stoul(arg.substr(11)));
        }
        if (arg.find("hpx.startup.inject_decode_error") != std::string::npos)
        {
            ini_arg_seen = true;
        }
    }

    std::fprintf(stderr, "REPRO: mode=%s pid=%d node=%u ini_arg_seen=%d\n",
        repro_mode.c_str(),
#if defined(__unix__) || defined(__APPLE__)
        static_cast<int>(::getpid()),
#else
        0,
#endif
        current_node, ini_arg_seen ? 1 : 0);
    std::fflush(stderr);

    bool const control = (repro_mode == "control");
    std::uint64_t const watchdog_s = control ? 30u : 60u;
    std::thread watchdog(watchdog_main, watchdog_s, control);

    int rc = 0;
    std::string escaped;
    try
    {
        hpx::init_params init_args;
        init_args.desc_cmdline = desc_commandline;
        rc = hpx::init(argc, argv, init_args);
    }
    catch (std::exception const& e)
    {
        escaped = e.what();
    }

    watchdog_armed.store(false);
    if (watchdog.joinable())
    {
        watchdog.join();
    }

    if (control)
    {
        // Expected path is watchdog exit 0 on hang. Reaching here is wrong.
        return exit_with("CONTROL hpx::init returned unexpectedly", 1);
    }

#if !defined(HPX_DEBUG)
    // inject/off require the hook; registered only under Debug (tripwire).
    return exit_with("CONFIG-MISMATCH not compiled with HPX_DEBUG", 78);
#else
    bool const fired = injection_has_fired();

    if (repro_mode == "off")
    {
        if (current_node == 0)
        {
            if (hpx_main_entered && rc == 0 && !fired)
            {
                return exit_with("PASS flag-off normal startup (root)", 0);
            }
            return exit_with("FAIL flag-off startup abnormal (root)", 1);
        }
        if (rc == 0 && !hpx_main_entered && !fired)
        {
            return exit_with("PASS flag-off normal startup (worker)", 0);
        }
        return exit_with("FAIL flag-off startup abnormal (worker)", 1);
    }

    // inject mode
    if (current_node != 0)
    {
        std::fprintf(stderr,
            "REPRO-RESULT-WORKER: informational rc=%d escaped=%d fired=%d\n",
            rc, escaped.empty() ? 0 : 1, fired ? 1 : 0);
        std::fflush(stderr);
        return 0;
    }

    // root verdict only
    if (!escaped.empty())
    {
        return exit_with(
            "INCONCLUSIVE exception escaped hpx::init (exit 5)", 5);
    }
    if (hpx_main_entered)
    {
        return exit_with("FAIL startup continued (exit 1)", 1);
    }
    if (rc == -1 && fired)
    {
        return exit_with(
            "PASS clean handled startup error: rc=-1 fired hpx_main not "
            "entered; message check MANUAL",
            0);
    }
    if (rc == -1 && !fired)
    {
        return exit_with(
            "INCONCLUSIVE rc=-1 but injection did not fire (exit 4)", 4);
    }
    if (rc == 0)
    {
        return exit_with("FAIL init returned success (exit 2)", 2);
    }
    {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "INCONCLUSIVE unexpected rc=%d",
            rc);
        return exit_with(buf, 4);
    }
#endif
}

#endif    // !HPX_COMPUTE_DEVICE_CODE
