//  Copyright (c) 2014 Grant Mercer
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);
std::uniform_int_distribution<> dis(0, (std::numeric_limits<int>::max)());

struct counting_output_iterator
  : hpx::util::iterator_adaptor<counting_output_iterator,
        std::vector<int>::iterator, void, std::forward_iterator_tag>
{
    using iterator_adaptor::iterator_adaptor;

    static inline std::atomic<std::size_t> increments{0};

private:
    friend class hpx::util::iterator_core_access;

    void increment()
    {
        increments.fetch_add(1, std::memory_order_relaxed);
        ++this->base_reference();
    }
};

void test_copy_if_output_traversal()
{
    using namespace hpx::execution;
    auto const policy =
        par.with(hpx::execution::experimental::static_chunk_size(256));
    std::vector<int> input(4096);
    std::iota(input.begin(), input.end(), 0);
    std::vector<int> output(input.size(), -1);
    std::vector<int> expected(output);
    auto const pred = [](int i) { return i % 3 == 0; };
    auto const end =
        std::copy_if(input.begin(), input.end(), expected.begin(), pred);
    auto const matches = std::distance(expected.begin(), end);

    auto check_copy = [&](auto const& execution_policy,
                          std::size_t max_increments) {
        std::fill(output.begin(), output.end(), -1);
        counting_output_iterator::increments = 0;
        auto const result = hpx::copy_if(execution_policy, input.begin(),
            input.end(), counting_output_iterator(output.begin()), pred);

        HPX_TEST(output == expected);
        HPX_TEST_EQ(std::distance(output.begin(), result.base()), matches);
        HPX_TEST_LTE(
            counting_output_iterator::increments.load(), max_increments);
    };

    check_copy(policy, 2 * static_cast<std::size_t>(matches));
    auto const single_chunk =
        par.with(hpx::execution::experimental::static_chunk_size(4096));
    check_copy(single_chunk, static_cast<std::size_t>(matches));

    std::atomic<std::size_t> calls{0};
    auto once_pred = [&](int i) {
        calls.fetch_add(1, std::memory_order_relaxed);
        return pred(i);
    };
    std::fill(output.begin(), output.end(), -1);
    auto const r1 = hpx::copy_if(policy, input.begin(), input.end(),
        counting_output_iterator(output.begin()), once_pred);
    HPX_TEST(output == expected);
    HPX_TEST_EQ(std::distance(output.begin(), r1.base()), matches);
    HPX_TEST_EQ(calls.load(), input.size());

    calls.store(0, std::memory_order_relaxed);
    auto twice_pred = hpx::simd_safe_function([&](int i) {
        calls.fetch_add(1, std::memory_order_relaxed);
        return pred(i);
    });
    std::fill(output.begin(), output.end(), -1);
    auto const r2 = hpx::copy_if(policy, input.begin(), input.end(),
        counting_output_iterator(output.begin()), twice_pred);
    HPX_TEST(output == expected);
    HPX_TEST_EQ(std::distance(output.begin(), r2.base()), matches);
    HPX_TEST_EQ(calls.load(), 2 * input.size());
}

void test_copy_if_seq()
{
    typedef std::vector<int>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, std::forward_iterator_tag>
        iterator;

    std::vector<int> c(10007);
    std::vector<int> d(c.size());
    auto middle = std::begin(c) + static_cast<std::ptrdiff_t>(c.size() / 2);
    std::iota(std::begin(c), middle, dis(gen));
    std::fill(middle, std::end(c), -1);

    hpx::copy_if(iterator(std::begin(c)), iterator(std::end(c)), std::begin(d),
        [](int i) { return !(i < 0); });

    std::size_t count = 0;
    HPX_TEST(std::equal(
        std::begin(c), middle, std::begin(d), [&count](int v1, int v2) -> bool {
            HPX_TEST_EQ(v1, v2);
            ++count;
            return v1 == v2;
        }));

    HPX_TEST(std::equal(middle, std::end(c), std::begin(d) + d.size() / 2,
        [&count](int v1, int v2) -> bool {
            HPX_TEST_NEQ(v1, v2);
            ++count;
            return v1 != v2;
        }));

    HPX_TEST_EQ(count, d.size());
}

template <typename ExPolicy>
void test_copy_if(ExPolicy&& policy)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    typedef std::vector<int>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, std::forward_iterator_tag>
        iterator;

    std::vector<int> c(10007);
    std::vector<int> d(c.size());
    auto middle = std::begin(c) + static_cast<std::ptrdiff_t>(c.size() / 2);
    std::iota(std::begin(c), middle, dis(gen));
    std::fill(middle, std::end(c), -1);

    hpx::copy_if(policy, iterator(std::begin(c)), iterator(std::end(c)),
        std::begin(d), [](int i) { return !(i < 0); });

    std::size_t count = 0;
    HPX_TEST(std::equal(
        std::begin(c), middle, std::begin(d), [&count](int v1, int v2) -> bool {
            HPX_TEST_EQ(v1, v2);
            ++count;
            return v1 == v2;
        }));

    HPX_TEST(std::equal(middle, std::end(c), std::begin(d) + d.size() / 2,
        [&count](int v1, int v2) -> bool {
            HPX_TEST_NEQ(v1, v2);
            ++count;
            return v1 != v2;
        }));

    HPX_TEST_EQ(count, d.size());
}

template <typename ExPolicy>
void test_copy_if_async(ExPolicy&& p)
{
    typedef std::vector<int>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, std::forward_iterator_tag>
        iterator;

    std::vector<int> c(10007);
    std::vector<int> d(c.size());
    auto middle = std::begin(c) + static_cast<std::ptrdiff_t>(c.size() / 2);
    std::iota(std::begin(c), middle, dis(gen));
    std::fill(middle, std::end(c), -1);

    auto f = hpx::copy_if(p, iterator(std::begin(c)), iterator(std::end(c)),
        std::begin(d), [](int i) { return !(i < 0); });
    f.wait();

    std::size_t count = 0;
    HPX_TEST(std::equal(
        std::begin(c), middle, std::begin(d), [&count](int v1, int v2) -> bool {
            HPX_TEST_EQ(v1, v2);
            ++count;
            return v1 == v2;
        }));

    HPX_TEST(std::equal(middle, std::end(c), std::begin(d) + d.size() / 2,
        [&count](int v1, int v2) -> bool {
            HPX_TEST_NEQ(v1, v2);
            ++count;
            return v1 != v2;
        }));

    HPX_TEST_EQ(count, d.size());
}

void test_copy_if()
{
    test_copy_if_seq();
    test_copy_if_output_traversal();

    test_copy_if(hpx::execution::seq);
    test_copy_if(hpx::execution::par);
    test_copy_if(hpx::execution::par_unseq);

    test_copy_if_async(hpx::execution::seq(hpx::execution::task));
    test_copy_if_async(hpx::execution::par(hpx::execution::task));
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    test_copy_if();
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
