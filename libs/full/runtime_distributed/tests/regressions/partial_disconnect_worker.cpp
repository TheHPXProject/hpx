//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper for partial_disconnect_shutdown_all. A worker that exits on request
// or stays alive until the application shuts it down. A marker file is
// written once hpx::init has returned on this locality.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/program_options.hpp>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>

void ping_locality() {}
HPX_PLAIN_ACTION(ping_locality, ping_locality_action)

// Ends this process if nothing else does, so a failed run leaves no worker
// behind.
void exit_later(int const ms)
{
    std::thread([ms] {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        std::_Exit(0);
    }).detach();
}
HPX_PLAIN_ACTION(exit_later, exit_later_action)

std::string marker_path;

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.contains("marker-file"))
    {
        marker_path = vm["marker-file"].as<std::string>();
    }
    return 0;
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("marker-file", value<std::string>(),
        "file written after this locality shut down");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.mode = hpx::runtime_mode::connect;

    int const result = hpx::init(argc, argv, init_args);
    if (!marker_path.empty())
    {
        std::ofstream marker(marker_path);
        marker << "shut down\n";
    }
    return result;
}

#else

int main()
{
    return 0;
}

#endif
