//  Copyright (c) 2021 Srinivas Yadav
//  Copyright (c) 2014 Grant Mercer
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/datapar.hpp>
#include <hpx/init.hpp>

#include <iostream>
#include <numeric>
#include <string>
#include <vector>

#include "../algorithms/copyn_tests.hpp"

////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_copy_n()
{
    test_copy_n(IteratorTag());

    test_copy_n(hpx::execution::simd, IteratorTag());
    test_copy_n(hpx::execution::par_simd, IteratorTag());

    test_copy_n_async(
        hpx::execution::simd(hpx::execution::task), IteratorTag());
    test_copy_n_async(
        hpx::execution::par_simd(hpx::execution::task), IteratorTag());
}

// long double isn't put into packs (std::simd::vec<long double> is a
// disabled type), so this copy takes the scalar loop
template <typename ExPolicy>
void test_copy_n_long_double(ExPolicy&& policy)
{
    std::vector<long double> c(10007);
    std::vector<long double> d(c.size());
    std::iota(c.begin(), c.end(), 0.5L);

    hpx::copy_n(policy, c.data(), c.size(), d.data());
    HPX_TEST(c == d);
}

void n_copy_test()
{
    test_copy_n<std::random_access_iterator_tag>();
    test_copy_n<std::forward_iterator_tag>();

    test_copy_n_long_double(hpx::execution::simd);
    test_copy_n_long_double(hpx::execution::par_simd);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    n_copy_test();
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
