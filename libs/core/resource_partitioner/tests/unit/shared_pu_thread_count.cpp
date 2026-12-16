//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// More threads than the PUs of the cores to use: without over-subscription
// each PU runs one thread. All functions returning the number of threads and
// the configuration have to agree on the number of those created.

#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/runtime.hpp>
#include <hpx/thread.hpp>

#include <cstddef>
#include <string>

std::size_t expected_threads = 0;

int hpx_main()
{
    HPX_TEST_EQ(hpx::get_num_worker_threads(), expected_threads);
    HPX_TEST_EQ(hpx::get_os_thread_count(), expected_threads);
    HPX_TEST_EQ(hpx::resource::get_num_threads(), expected_threads);
    HPX_TEST_EQ(hpx::get_config_entry("hpx.os_threads", ""),
        std::to_string(expected_threads));

    return hpx::local::finalize();
}

void test(char* name, std::size_t const threads, std::size_t const expected)
{
    expected_threads = expected;

    std::string threads_option = "--hpx:threads=" + std::to_string(threads);
    std::string cores_option = "--hpx:cores=1";
    char* argv[] = {name, threads_option.data(), cores_option.data(), nullptr};

    HPX_TEST_EQ(hpx::local::init(hpx_main, 3, argv), 0);
}

int main(int, char* argv[])
{
    std::size_t const core_pus =
        hpx::threads::create_topology().get_number_of_core_pus(0);

    // one thread on each PU of the core
    test(argv[0], core_pus, core_pus);

#if !defined(__APPLE__)
    // One thread more than PUs, if the machine has that many. Not on macOS,
    // where threads aren't bound and --hpx:cores has no effect on them.
    if (core_pus < hpx::threads::hardware_concurrency())
    {
        test(argv[0], core_pus + 1, core_pus);
    }
#endif

    return hpx::util::report_errors();
}
