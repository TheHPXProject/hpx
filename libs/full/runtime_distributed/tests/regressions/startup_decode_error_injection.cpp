//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// Debug regression test: a startup decode failure reported during
// runtime_distributed construction must not hang bootstrap peers.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_DEBUG)
#include <hpx/modules/parcelset.hpp>
#include <hpx/parcelset/detail/startup_failure_injection.hpp>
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

    void watchdog_main(std::uint64_t const seconds)
    {
        std::unique_lock<std::mutex> lk(wd_mtx);
        if (!wd_cv.wait_for(
                lk, std::chrono::seconds(seconds), [] { return wd_done; }))
        {
            std::fprintf(stderr,
                "startup_decode_error_injection: hpx::init did not return on "
                "node %u within %llu s\n",
                current_node, static_cast<unsigned long long>(seconds));
            std::fflush(stderr);
            std::_Exit(1);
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
        po::value<std::string>()->default_value("inject"), "inject | off");

    po::variables_map vm;
    po::store(po::command_line_parser(argc, argv)
                  .options(desc_commandline)
                  .allow_unregistered()
                  .run(),
        vm);
    po::notify(vm);

    repro_mode = vm["repro-mode"].as<std::string>();

    for (int i = 1; i < argc; ++i)
    {
        std::string const arg = argv[i];
        if (arg.rfind("--hpx:node=", 0) == 0)
        {
            current_node =
                static_cast<std::uint32_t>(std::stoul(arg.substr(11)));
        }
    }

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
    HPX_TEST_MSG(false, "test requires an HPX_DEBUG build");
#else
    bool const fired = injection_has_fired();

    if (repro_mode == "off")
    {
        HPX_TEST(escaped.empty());
        if (current_node == 0)
        {
            HPX_TEST(hpx_main_entered);
            HPX_TEST_EQ(rc, 0);
            HPX_TEST(!fired);
        }
        else
        {
            HPX_TEST_EQ(rc, 0);
            HPX_TEST(!hpx_main_entered);
            HPX_TEST(!fired);
        }
    }
    else
    {
        // inject mode
        if (current_node != 0)
        {
            // Worker result is informational; the root locality reports the
            // regression verdict.
        }
        else
        {
            HPX_TEST(escaped.empty());
            HPX_TEST(!hpx_main_entered);
            HPX_TEST(fired);
            HPX_TEST_EQ(rc, -1);
        }
    }
#endif

    return hpx::util::report_errors();
}

#endif    // !HPX_COMPUTE_DEVICE_CODE