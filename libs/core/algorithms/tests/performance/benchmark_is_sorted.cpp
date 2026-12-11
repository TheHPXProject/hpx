//  Copyright (c) 2026 Aryan K. Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/program_options.hpp>

#include <cstddef>
#include <iostream>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

bool volatile is_sorted_result = false;

int hpx_main(hpx::program_options::variables_map& vm)
{
    std::size_t const vector_size = vm["vector_size"].as<std::size_t>();
    std::size_t const break_pos = vm["break_pos"].as<std::size_t>();
    int const test_count = vm["test_count"].as<int>();

    if (test_count < 1 || vector_size < 1 ||
        vector_size >
            static_cast<std::size_t>((std::numeric_limits<int>::max)()))
    {
        std::cerr << "test_count must be >= 1 and vector_size must be in [1, "
                  << (std::numeric_limits<int>::max)() << "]\n";
        HPX_TEST(false);
        return hpx::local::finalize();
    }

    hpx::util::perftests_init(vm, "benchmark_is_sorted");

    std::vector<int> values(vector_size);
    std::iota(values.begin(), values.end(), 0);
    if (break_pos > 0 && break_pos < vector_size)
        values[break_pos] = -1;

    hpx::util::perftests_report("hpx::is_sorted", "seq", test_count, [&] {
        is_sorted_result =
            hpx::is_sorted(hpx::execution::seq, values.begin(), values.end());
    });

    hpx::util::perftests_report("hpx::is_sorted", "simd", test_count, [&] {
        is_sorted_result =
            hpx::is_sorted(hpx::execution::simd, values.begin(), values.end());
    });

    hpx::util::perftests_report("hpx::is_sorted", "par", test_count, [&] {
        is_sorted_result =
            hpx::is_sorted(hpx::execution::par, values.begin(), values.end());
    });

    hpx::util::perftests_report("hpx::is_sorted", "par_simd", test_count, [&] {
        is_sorted_result = hpx::is_sorted(
            hpx::execution::par_simd, values.begin(), values.end());
    });

    hpx::util::perftests_print_times();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("vector_size",
        value<std::size_t>()->default_value(1000000),
        "number of values")("break_pos",
        value<std::size_t>()->default_value(
            (std::numeric_limits<std::size_t>::max)()),
        "index of first inversion (default: sorted input)")("test_count",
        value<int>()->default_value(100), "number of repetitions");

    std::vector<std::string> const cfg = {"hpx.os_threads=all"};
    hpx::util::perftests_cfg(desc_commandline);

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
