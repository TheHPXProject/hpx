//  Copyright (c) 2016-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy>
void test_for_loop_idx(ExPolicy&& policy)
{
    static_assert(hpx::is_execution_policy_v<ExPolicy>,
        "hpx::is_execution_policy_v<ExPolicy>");

    std::vector<std::size_t> c(10007);
    std::iota(std::begin(c), std::end(c), gen());

    hpx::experimental::for_loop(std::forward<ExPolicy>(policy), 0,
        static_cast<int>(c.size()), [&c](auto i) {
            for (std::size_t e = 0; e < hpx::parallel::traits::size(i); ++e)
                c[hpx::parallel::traits::get(i, e)] = 42;
        });

    // verify values
    std::size_t count = 0;
    std::for_each(std::begin(c), std::end(c), [&count](std::size_t v) -> void {
        HPX_TEST_EQ(v, static_cast<std::size_t>(42));
        ++count;
    });
    HPX_TEST_EQ(count, c.size());
}

template <typename ExPolicy>
void test_for_loop_idx_async(ExPolicy&& p)
{
    std::vector<std::size_t> c(10007);
    std::iota(std::begin(c), std::end(c), gen());

    auto f = hpx::experimental::for_loop(
        std::forward<ExPolicy>(p), 0, static_cast<int>(c.size()), [&c](auto i) {
            for (std::size_t e = 0; e < hpx::parallel::traits::size(i); ++e)
                c[hpx::parallel::traits::get(i, e)] = 42;
        });
    f.wait();

    // verify values
    std::size_t count = 0;
    std::for_each(std::begin(c), std::end(c), [&count](std::size_t v) -> void {
        HPX_TEST_EQ(v, static_cast<std::size_t>(42));
        ++count;
    });
    HPX_TEST_EQ(count, c.size());
}

// the loop over integral bounds calls the function with packs of indices
// (one index each only for the elements that don't fill a pack); the lanes
// of the packs are those the backend gives the policy's lane count, which
// may differ from it (SVE, for instance)
template <typename ExPolicy>
void test_for_loop_idx_lanes(ExPolicy&& policy)
{
    constexpr std::size_t expected_lanes = hpx::parallel::traits::
        vector_pack_size_v<hpx::parallel::traits::vector_pack_type_t<int,
            hpx::execution::policy_traits<std::decay_t<ExPolicy>>::num_lanes>>;

    std::atomic<std::size_t> widest(0);
    std::atomic<std::size_t> covered(0);

    // chunks of a fixed size: with the default chunk size the parts get
    // shorter than one pack on machines with many cores
    hpx::execution::experimental::static_chunk_size const chunk(1000);

    constexpr int size = 10007;
    hpx::experimental::for_loop(
        std::forward<ExPolicy>(policy).with(chunk), 0, size, [&](auto i) {
            std::size_t const lanes = hpx::parallel::traits::size(i);
            covered += lanes;
            std::size_t current = widest.load();
            while (lanes > current &&
                !widest.compare_exchange_weak(current, lanes))
            {
            }
        });

    HPX_TEST_EQ(covered.load(), static_cast<std::size_t>(size));
    HPX_TEST_EQ(widest.load(), expected_lanes);
}

// induction and reduction objects step once per call, so the loops with
// them call the function with one index at a time
template <typename ExPolicy>
void test_for_loop_idx_induction(ExPolicy&& policy)
{
    constexpr int size = 10007;
    std::vector<int> c(size, -1);
    long long sum = 0;

    hpx::experimental::for_loop(policy, 0, size,
        hpx::experimental::induction(0), hpx::experimental::reduction_plus(sum),
        [&c](int i, int ind, long long& s) {
            c[i] = ind;
            s += i;
        });

    for (int i = 0; i != size; ++i)
    {
        HPX_TEST_EQ(c[i], i);
    }
    HPX_TEST_EQ(sum, static_cast<long long>(size) * (size - 1) / 2);

    // the function gets indices of the type of the bounds, also for types
    // narrower than int
    std::vector<int> d(1000, -1);
    std::atomic<bool> other_type(false);
    hpx::experimental::for_loop(std::forward<ExPolicy>(policy), short(0),
        short(1000), hpx::experimental::induction(0),
        [&d, &other_type](auto i, int ind) {
            if constexpr (!std::is_same_v<decltype(i), short>)
            {
                other_type = true;
            }
            d[static_cast<std::size_t>(i)] = ind;
        });
    HPX_TEST(!other_type);
    for (int i = 0; i != 1000; ++i)
    {
        HPX_TEST_EQ(d[static_cast<std::size_t>(i)], i);
    }
}

void for_loop_test_idx()
{
    using namespace hpx::execution;

    test_for_loop_idx(simd);
    test_for_loop_idx(par_simd);

    test_for_loop_idx_async(simd(task));
    test_for_loop_idx_async(par_simd(task));

    test_for_loop_idx(fixed_size_simd<4>);
    test_for_loop_idx(par_fixed_size_simd<4>);

    test_for_loop_idx_async(fixed_size_simd<4>(task));
    test_for_loop_idx_async(par_fixed_size_simd<4>(task));

    test_for_loop_idx_lanes(simd);
    test_for_loop_idx_lanes(par_simd);
    test_for_loop_idx_lanes(fixed_size_simd<4>);
    test_for_loop_idx_lanes(par_fixed_size_simd<4>);

    test_for_loop_idx_induction(simd);
    test_for_loop_idx_induction(par_simd);
    test_for_loop_idx_induction(fixed_size_simd<4>);
    test_for_loop_idx_induction(par_fixed_size_simd<4>);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.contains("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    for_loop_test_idx();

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

    // By default, this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
