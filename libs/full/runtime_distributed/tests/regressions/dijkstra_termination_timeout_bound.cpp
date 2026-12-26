//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <string>
#include <vector>

bool token_drop_ready()
{
    return false;
}
HPX_PLAIN_ACTION(token_drop_ready, token_drop_ready_action)

int hpx_main(hpx::program_options::variables_map& vm)
{
    namespace process = hpx::components::process;

    process::child child = process::launch_connecting_locality(
        vm["launch"].as<std::string>(), {"--hpx:threads=1"}, {}, 0);
    child.wait();
    HPX_TEST(child);

    std::vector<hpx::id_type> const workers = hpx::find_remote_localities();
    HPX_TEST_EQ(workers.size(), std::size_t(1));
    if (workers.size() == 1)
    {
        bool ready = false;
        for (int i = 0; i != 100 && !ready; ++i)
        {
            ready = hpx::async<token_drop_ready_action>(workers.front()).get();
            if (!ready)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        HPX_TEST(ready);
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using hpx::program_options::options_description;
    using hpx::program_options::value;

    options_description options("Termination timeout bound test");
    // clang-format off
    options.add_options()
        ("launch", value<std::string>()->required(),
            "worker executable to launch as a connecting locality")
    ;
    // clang-format on

    hpx::init_params init_args;
    init_args.desc_cmdline = options;
    init_args.cfg = {"hpx.expect_connecting_localities!=1",
        "hpx.termination_detection.send_timeout=50",
        "hpx.termination_detection.max_timed_out_probes=2"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    HPX_TEST(hpx::components::server::detail::
                 dijkstra_timeout_bound_hits_for_testing() > 0);
    return hpx::util::report_errors();
}
