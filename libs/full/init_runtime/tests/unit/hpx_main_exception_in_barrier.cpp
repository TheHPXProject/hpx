//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// #8967: An exception from hpx_main on one locality hangs the application when
// another waits in a barrier
//
// hpx_main runs on all localities. One of them (--throwing-locality, 1 by
// default) throws from it before it reaches the global barrier, the others
// wait in that barrier, which can't complete anymore. The application has to
// end with an error on all localities instead of waiting forever: this test is
// expected to fail, and hpxrun.py reports success only if every process
// returns an error. Without the fix it runs until ctest's timeout ends it.
//
// The throwing locality matters: the root locality (0) runs the shutdown of
// all localities. If another locality throws, the root waits in the barrier
// when it's asked to shut down; if the root throws, it starts the shutdown
// itself while the others wait in the barrier.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    if (hpx::get_locality_id() == vm["throwing-locality"].as<std::uint32_t>())
    {
        // the failure the other localities must not wait for
        throw std::runtime_error("this exception from hpx_main is expected");
    }

    // Can't complete: the throwing locality never enters the barrier. Ending
    // the application must abort this wait, which then throws.
    hpx::distributed::barrier::synchronize();

    // The barrier must not complete without all localities: report that as
    // unexpected, the expected result is an error
    std::cerr << "unexpected: the barrier completed on locality "
              << hpx::get_locality_id() << "\n";
    hpx::finalize();
    return 0;
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc(
        "usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc.add_options()
        ("throwing-locality",
         hpx::program_options::value<std::uint32_t>()->default_value(1),
         "the locality whose hpx_main throws");
    // clang-format on

    // run hpx_main on all localities
    std::vector<std::string> const cfg = {"hpx.run_hpx_main!=1"};

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = cfg;

    return hpx::init(argc, argv, init_args);
}
#endif
