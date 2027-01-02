//  Copyright (c) 2014-2015 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iostream>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

#include "test_utils.hpp"

///////////////////////////////////////////////////////////////////////////////
void exclusive_scan_benchmark()
{
    try
    {
#if defined(HPX_DEBUG)
        std::vector<double> c(1000000);
#else
        std::vector<double> c(100000000);
#endif
        std::vector<double> d(c.size());
        std::fill(std::begin(c), std::end(c), 1.0);

        double const val(0);
        auto op = [](double v1, double v2) { return v1 + v2; };

        hpx::chrono::high_resolution_timer t;
        hpx::exclusive_scan(hpx::execution::par, std::begin(c), std::end(c),
            std::begin(d), val, op);
        double elapsed = t.elapsed();

        // verify values
        std::vector<double> e(c.size());
        hpx::parallel::detail::scalar_exclusive_scan(
            std::begin(c), std::end(c), std::begin(e), val, op);

        bool ok = std::equal(std::begin(d), std::end(d), std::begin(e));
        HPX_TEST(ok);
        if (ok)
        {
            // CDash graph plotting
            hpx::util::print_cdash_timing("ExclusiveScanTime", elapsed);
        }
    }
    catch (...)
    {
        HPX_TEST(false);
    }
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_exclusive_scan1(IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(10007);
    std::vector<std::size_t> d(c.size());
    std::fill(std::begin(c), std::end(c), std::size_t(1));

    std::size_t const val(0);
    auto op = [](std::size_t v1, std::size_t v2) { return v1 + v2; };

    hpx::exclusive_scan(
        iterator(std::begin(c)), iterator(std::end(c)), std::begin(d), val, op);

    // verify values
    std::vector<std::size_t> e(c.size());
    hpx::parallel::detail::scalar_exclusive_scan(
        std::begin(c), std::end(c), std::begin(e), val, op);

    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(e)));

#if defined(HPX_HAVE_CXX17_STD_SCAN_ALGORITHMS)
    std::vector<std::size_t> f(c.size());
    std::exclusive_scan(std::begin(c), std::end(c), std::begin(f), val, op);
    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(f)));
#endif
}

template <typename ExPolicy, typename IteratorTag>
void test_exclusive_scan1(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(10007);
    std::vector<std::size_t> d(c.size());
    std::fill(std::begin(c), std::end(c), std::size_t(1));

    std::size_t const val(0);
    auto op = [](std::size_t v1, std::size_t v2) { return v1 + v2; };

    hpx::exclusive_scan(policy, iterator(std::begin(c)), iterator(std::end(c)),
        std::begin(d), val, op);

    // verify values
    std::vector<std::size_t> e(c.size());
    hpx::parallel::detail::scalar_exclusive_scan(
        std::begin(c), std::end(c), std::begin(e), val, op);

    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(e)));

#if defined(HPX_HAVE_CXX17_STD_SCAN_ALGORITHMS)
    std::vector<std::size_t> f(c.size());
    std::exclusive_scan(std::begin(c), std::end(c), std::begin(f), val, op);
    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(f)));
#endif
}

template <typename ExPolicy, typename IteratorTag>
void test_exclusive_scan1_async(ExPolicy p, IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(10007);
    std::vector<std::size_t> d(c.size());
    std::fill(std::begin(c), std::end(c), std::size_t(1));

    std::size_t const val(0);
    auto op = [](std::size_t v1, std::size_t v2) { return v1 + v2; };

    hpx::future<void> fut = hpx::exclusive_scan(p, iterator(std::begin(c)),
        iterator(std::end(c)), std::begin(d), val, op);
    fut.wait();

    // verify values
    std::vector<std::size_t> e(c.size());
    hpx::parallel::detail::scalar_exclusive_scan(
        std::begin(c), std::end(c), std::begin(e), val, op);

    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(e)));

#if defined(HPX_HAVE_CXX17_STD_SCAN_ALGORITHMS)
    std::vector<std::size_t> f(c.size());
    std::exclusive_scan(std::begin(c), std::end(c), std::begin(f), val, op);
    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(f)));
#endif
}

template <typename IteratorTag>
void test_exclusive_scan1()
{
    using namespace hpx::execution;

    test_exclusive_scan1(IteratorTag());
    test_exclusive_scan1(seq, IteratorTag());
    test_exclusive_scan1(par, IteratorTag());
    test_exclusive_scan1(par_unseq, IteratorTag());

    test_exclusive_scan1_async(seq(task), IteratorTag());
    test_exclusive_scan1_async(par(task), IteratorTag());
}

void exclusive_scan_test1()
{
    test_exclusive_scan1<std::random_access_iterator_tag>();
    test_exclusive_scan1<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename T>
void test_exclusive_scan_integral_promotion()
{
    std::vector<T> in(2049, T(1));
    std::vector<T> out(in.size());
    std::vector<T> expected(in.size());

#if defined(HPX_HAVE_CXX17_STD_SCAN_ALGORITHMS)
    std::exclusive_scan(
        in.begin(), in.end(), expected.begin(), T(0), std::plus<>{});
#else
    hpx::parallel::detail::scalar_exclusive_scan(
        in.begin(), in.end(), expected.begin(), T(0), std::plus<>{});
#endif

    hpx::exclusive_scan(hpx::execution::par, in.begin(), in.end(), out.begin(),
        T(0), std::plus<>{});
    HPX_TEST(std::equal(out.begin(), out.end(), expected.begin()));

    std::fill(out.begin(), out.end(), T(0));
    hpx::exclusive_scan(hpx::execution::par.with(
                            hpx::execution::experimental::auto_chunk_size()),
        in.begin(), in.end(), out.begin(), T(0), std::plus<>{});
    HPX_TEST(std::equal(out.begin(), out.end(), expected.begin()));

    std::fill(out.begin(), out.end(), T(0));
    hpx::exclusive_scan(hpx::execution::par(hpx::execution::task), in.begin(),
        in.end(), out.begin(), T(0), std::plus<>{})
        .get();
    HPX_TEST(std::equal(out.begin(), out.end(), expected.begin()));
}

void exclusive_scan_promotion_and_mixed_types_test()
{
    test_exclusive_scan_integral_promotion<char>();
    test_exclusive_scan_integral_promotion<signed char>();
    test_exclusive_scan_integral_promotion<unsigned char>();
    test_exclusive_scan_integral_promotion<short>();
    test_exclusive_scan_integral_promotion<unsigned short>();

    // Mixed input/output/init types (e.g. int -> float)
    std::vector<int> in(2049, 1);
    std::vector<float> out(in.size());
    std::vector<float> expected(in.size());

#if defined(HPX_HAVE_CXX17_STD_SCAN_ALGORITHMS)
    std::exclusive_scan(
        in.begin(), in.end(), expected.begin(), 2, std::plus<>{});
#else
    hpx::parallel::detail::scalar_exclusive_scan(
        in.begin(), in.end(), expected.begin(), 2, std::plus<>{});
#endif

    hpx::exclusive_scan(hpx::execution::par, in.begin(), in.end(), out.begin(),
        2, std::plus<>{});
    HPX_TEST(std::equal(out.begin(), out.end(), expected.begin()));

    std::fill(out.begin(), out.end(), 0.0f);
    hpx::exclusive_scan(hpx::execution::par.with(
                            hpx::execution::experimental::auto_chunk_size()),
        in.begin(), in.end(), out.begin(), 2, std::plus<>{});
    HPX_TEST(std::equal(out.begin(), out.end(), expected.begin()));

    std::fill(out.begin(), out.end(), 0.0f);
    hpx::exclusive_scan(hpx::execution::par(hpx::execution::task), in.begin(),
        in.end(), out.begin(), 2, std::plus<>{})
        .get();
    HPX_TEST(std::equal(out.begin(), out.end(), expected.begin()));
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);

    exclusive_scan_test1();
    exclusive_scan_promotion_and_mixed_types_test();
    exclusive_scan_benchmark();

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
