//  Copyright (c) 2024 Arpit Khandelwal
//  Copyright (c) 2021 Srinivas Yadav
//  Copyright (c) 2014 Grant Mercer
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <iostream>
#include <string>
#include <vector>

#include "find_last_if_not_tests.hpp"

////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_find_last_if_not()
{
    using namespace hpx::execution;

    test_find_last_if_not(IteratorTag());

    test_find_last_if_not(seq, IteratorTag());
    test_find_last_if_not(par, IteratorTag());
    test_find_last_if_not(par_unseq, IteratorTag());

    test_find_last_if_not_async(seq(task), IteratorTag());
    test_find_last_if_not_async(par(task), IteratorTag());
}

void find_last_if_not_test()
{
    test_find_last_if_not<std::random_access_iterator_tag>();
    test_find_last_if_not<std::forward_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_find_last_if_not_exception()
{
    using namespace hpx::execution;

    test_find_last_if_not_exception(IteratorTag());

    test_find_last_if_not_exception(seq, IteratorTag());
    test_find_last_if_not_exception(par, IteratorTag());

    test_find_last_if_not_exception_async(seq(task), IteratorTag());
    test_find_last_if_not_exception_async(par(task), IteratorTag());
}

void find_last_if_not_exception_test()
{
    test_find_last_if_not_exception<std::random_access_iterator_tag>();
    test_find_last_if_not_exception<std::forward_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_find_last_if_not_bad_alloc()
{
    using namespace hpx::execution;

    test_find_last_if_not_bad_alloc(seq, IteratorTag());
    test_find_last_if_not_bad_alloc(par, IteratorTag());

    test_find_last_if_not_bad_alloc_async(seq(task), IteratorTag());
    test_find_last_if_not_bad_alloc_async(par(task), IteratorTag());
}

void find_last_if_not_bad_alloc_test()
{
    test_find_last_if_not_bad_alloc<std::random_access_iterator_tag>();
    test_find_last_if_not_bad_alloc<std::forward_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////
// The algorithm hands the predicate what the iterator gives, here the proxies
// of a std::vector<bool>, not an lvalue.
struct is_set
{
    using reference = std::vector<bool>::reference;

    bool operator()(reference&& value) const
    {
        return value;
    }
    bool operator()(bool const value) const
    {
        return value;
    }
    bool operator()(reference&) const = delete;
};

void find_last_if_not_proxy_test()
{
    std::vector<bool> c(1007, true);
    c[3] = false;
    c[501] = false;

    HPX_TEST(
        hpx::find_last_if_not(c.begin(), c.end(), is_set()) == c.begin() + 501);
    HPX_TEST(hpx::find_last_if_not(c.begin(), c.begin() + 3, is_set()) ==
        c.begin() + 3);

    using hpx::execution::par;
    HPX_TEST(hpx::find_last_if_not(par, c.begin(), c.end(), is_set()) ==
        c.begin() + 501);
    HPX_TEST(hpx::find_last_if_not(par, c.begin(), c.begin() + 3, is_set()) ==
        c.begin() + 3);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    find_last_if_not_test();
    find_last_if_not_exception_test();
    find_last_if_not_bad_alloc_test();
    find_last_if_not_proxy_test();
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
