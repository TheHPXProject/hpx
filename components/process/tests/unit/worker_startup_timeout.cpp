//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper of the startup_timeout test: it connects to the test as a new
// locality.
//
// --hang-at-startup: its startup never ends, after it has registered
// --run-for=<ms>:    it stays connected for that long once it runs

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>

#include <chrono>
#include <string>
#include <string_view>
#include <vector>

namespace {

    std::chrono::milliseconds run_for{0};
}

int hpx_main()
{
    hpx::this_thread::sleep_for(run_for);
    return hpx::disconnect();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;

    // HPX doesn't get to see the options of this program
    std::vector<char*> args;
    for (int i = 0; i != argc; ++i)
    {
        constexpr std::string_view run_for_option = "--run-for=";

        std::string_view const arg = argv[i];
        if (arg == "--hang-at-startup")
        {
            init_args.startup = [] {
                for (;;)
                {
                    hpx::this_thread::sleep_for(std::chrono::seconds(1));
                }
            };
        }
        else if (arg.starts_with(run_for_option))
        {
            run_for = std::chrono::milliseconds(
                std::stoi(std::string(arg.substr(run_for_option.size()))));
        }
        else
        {
            args.push_back(argv[i]);
        }
    }

    args.push_back(nullptr);
    return hpx::init(static_cast<int>(args.size() - 1), args.data(), init_args);
}

#endif
