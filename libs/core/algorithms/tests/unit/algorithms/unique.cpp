//  Copyright (c) 2017 Taeguk Kwon
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "test_utils.hpp"
#include "unique_tests.hpp"

////////////////////////////////////////////////////////////////////////////
void test_unique_move_only()
{
    std::unique_ptr<int> values[4];
    values[2] = std::make_unique<int>(42);
    auto end = hpx::unique(values, values + 4);
    HPX_TEST(end == values + 3);
    HPX_TEST(!values[0]);
    HPX_TEST(values[1] && *values[1] == 42);
    HPX_TEST(!values[2]);

    struct record
    {
        std::unique_ptr<int> key;
    };

    record rows[3];
    rows[2].key = std::make_unique<int>(7);
    auto tail =
        hpx::ranges::unique(rows, rows + 3, std::equal_to<>{}, &record::key);
    HPX_TEST(tail.begin() == rows + 2);
    HPX_TEST(rows[1].key && *rows[1].key == 7);
}

void unique_test()
{
    test_unique_move_only();
    std::cout << "--- unique_test ---" << std::endl;
    test_unique<std::random_access_iterator_tag>();
    test_unique<std::bidirectional_iterator_tag>();
    test_unique<std::forward_iterator_tag>();
    test_unique_large();
    test_unique_bool();
}

void unique_exception_test()
{
    std::cout << "--- unique_exception_test ---" << std::endl;
    test_unique_exception<std::random_access_iterator_tag>();
    test_unique_exception<std::bidirectional_iterator_tag>();
    test_unique_exception<std::forward_iterator_tag>();
}

void unique_bad_alloc_test()
{
    std::cout << "--- unique_bad_alloc_test ---" << std::endl;
    test_unique_bad_alloc<std::random_access_iterator_tag>();
    test_unique_bad_alloc<std::bidirectional_iterator_tag>();
    test_unique_bad_alloc<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);

    unique_test();
    unique_exception_test();
    unique_bad_alloc_test();

    std::cout << "Test Finish!" << std::endl;

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // add command line option which controls the random number generator seed
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    // By default this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
