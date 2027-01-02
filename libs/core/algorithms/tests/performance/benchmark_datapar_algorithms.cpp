//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Times the datapar algorithms (see benchmark_datapar_algorithms.hpp) on the
// cores of this program; the number of cores is set with --hpx:threads. The
// par policies run on the executor --executor names (parallel_executor or
// shared_suspending_fork_join_executor).

#include <hpx/execution.hpp>
#include <hpx/init.hpp>

#include <iostream>
#include <string>

#include "benchmark_datapar_algorithms.hpp"

int hpx_main(hpx::program_options::variables_map& vm)
{
    using namespace datapar_benchmark;
    print_preamble(vm);

    std::string const executor = vm["executor"].as<std::string>();
    std::cout << "# executor " << executor << '\n';
    if (executor == "parallel")
    {
        run(host_target<hpx::execution::parallel_executor>{}, vm);
    }
    else if (executor == "shared_suspending_fork_join")
    {
        using hpx::execution::experimental::
            shared_suspending_fork_join_executor;
        run(host_target<shared_suspending_fork_join_executor>{}, vm);
    }
    else
    {
        std::cerr << "unknown executor " << executor << "\n";
    }
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;

    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    datapar_benchmark::add_options(desc_commandline);

    // clang-format off
    desc_commandline.add_options()
        ("executor", value<std::string>()->default_value("parallel"),
         "executor of the par policies: parallel or "
         "shared_suspending_fork_join")
        ;
    // clang-format on

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    return hpx::local::init(hpx_main, argc, argv, init_args);
}
