//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// Debug regression: early report_error during the runtime_distributed
// constructor (Addresses #8278). The hook is HPX_DEBUG-only, and the test is
// disabled outside Debug configurations. Not a proof that the original MSVC
// failure is fixed.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_DEBUG)
#include <hpx/parcelset/startup_failure_injection.hpp>
#endif

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/types.h>
#include <unistd.h>
#endif

namespace {
    std::string repro_mode = "inject";    // inject | off
    std::uint32_t current_node = static_cast<std::uint32_t>(-1);
    bool hpx_main_entered = false;

    std::mutex wd_mtx;
    std::condition_variable wd_cv;
    bool wd_done = false;

    int exit_with(char const* verdict, int code)
    {
        std::fprintf(stderr, "REPRO-RESULT: %s\n", verdict);
        std::fflush(stderr);
        return code;
    }

    void watchdog_main(std::uint64_t const seconds)
    {
        std::unique_lock<std::mutex> lk(wd_mtx);
        if (!wd_cv.wait_for(
                lk, std::chrono::seconds(seconds), [] { return wd_done; }))
        {
            std::fprintf(stderr,
                "REPRO-RESULT: HANG node=%u hpx::init did not return in %llu "
                "s\n",
                current_node, static_cast<unsigned long long>(seconds));
            std::fflush(stderr);
            std::_Exit(86);
        }
    }

    void watchdog_finish(std::thread& wd)
    {
        {
            std::lock_guard<std::mutex> lk(wd_mtx);
            wd_done = true;
        }
        wd_cv.notify_all();
        if (wd.joinable())
        {
            wd.join();
        }
    }

    bool injection_has_fired()
    {
#if defined(HPX_DEBUG)
        return hpx::parcelset::injection_has_fired();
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
        po::value<std::string>()->default_value("inject"), "inject | off");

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

    std::thread watchdog(watchdog_main, 60u);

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

    watchdog_finish(watchdog);

#if !defined(HPX_DEBUG)
    // inject/off require the hook; registered only under Debug (tripwire).
    return exit_with("CONFIG-MISMATCH not compiled with HPX_DEBUG", 78);
#else
    bool const fired = injection_has_fired();

    if (repro_mode == "off")
    {
        if (!escaped.empty())
        {
            return exit_with(
                "FAIL off exception escaped hpx::init (exit 1)", 1);
        }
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
        std::snprintf(buf, sizeof(buf), "INCONCLUSIVE unexpected rc=%d", rc);
        return exit_with(buf, 4);
    }
#endif
}

#endif    // !HPX_COMPUTE_DEVICE_CODE
