//  Copyright (c) 2024 Tobias Wukovitsch
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>

#include <iostream>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

#include "reduce_tests.hpp"

template <typename IteratorTag>
void reduce_sender_test()
{
    using namespace hpx::execution;
    test_reduce_sender(hpx::launch::sync, seq(task), IteratorTag());
    test_reduce_sender(hpx::launch::sync, unseq(task), IteratorTag());

    test_reduce_sender(hpx::launch::async, par(task), IteratorTag());
    test_reduce_sender(hpx::launch::async, par_unseq(task), IteratorTag());
}

void test_reduce_sync_scheduler()
{
    namespace ex = hpx::execution::experimental;
    auto const scheduler =
        ex::thread_pool_policy_scheduler<hpx::launch>(hpx::launch::async);
    auto const policy =
        hpx::execution::par.on(ex::explicit_scheduler_executor(scheduler));

    std::vector<int> values(1000);
    std::iota(values.begin(), values.end(), 0);
    auto const expected = std::accumulate(values.begin(), values.end(), 0);

    HPX_TEST_EQ(hpx::reduce(policy, values.begin(), values.end(), 0), expected);
    HPX_TEST_EQ(
        hpx::reduce(scheduler, values.begin(), values.end(), 0), expected);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    reduce_sender_test<std::forward_iterator_tag>();
    reduce_sender_test<std::random_access_iterator_tag>();
    test_reduce_sync_scheduler();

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
