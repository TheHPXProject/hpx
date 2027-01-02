//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper for the failure_detection_lost_results test, which launches this
// executable as an additional locality. It takes part in supervision until the
// test makes it crash (or disconnects it).
//
// With --result-file, it writes whether its supervision dispatcher is still
// initialized to that file once hpx::init() returned: "1" or "0" (see the
// test force_disconnected_supervised_peer).

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "failure_detection_lost_results_actions.hpp"

#include <fstream>
#include <string>

int hpx_main()
{
    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::init(hpx::launch::sync);

    // stays connected until it crashes
    return 0;
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("result-file", value<std::string>()->default_value(""),
        "the file to write to whether supervision is still initialized once "
        "hpx::init() returned");

    // The runtime's variables_map is gone once hpx::init() returned, so the
    // option is taken from the command line here.
    std::string result_file;
    std::string const option = "--result-file=";
    for (int i = 1; i < argc; ++i)
    {
        if (std::string const arg = argv[i]; arg.starts_with(option))
        {
            result_file = arg.substr(option.size());
        }
    }

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.mode = hpx::runtime_mode::connect;

    int const result = hpx::init(argc, argv, init_args);

    // The runtime has ended, and with it has to have ended this locality's
    // supervision dispatcher, however the runtime ended.
    if (!result_file.empty())
    {
        std::ofstream(result_file)
            << (hpx::supervision::is_initialized() ? "1" : "0") << "\n";
    }
    return result;
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
