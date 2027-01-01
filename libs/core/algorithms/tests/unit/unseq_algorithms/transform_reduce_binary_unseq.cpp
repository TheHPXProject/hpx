//  Copyright (c) 2015 Daniel Bourgeois
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

#include "../algorithms/transform_reduce_binary_tests.hpp"

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_transform_reduce_binary()
{
    using namespace hpx::execution;

    test_transform_reduce_binary(unseq, IteratorTag());
    test_transform_reduce_binary(par_unseq, IteratorTag());

    test_transform_reduce_binary_async(unseq(task), IteratorTag());
    test_transform_reduce_binary_async(par_unseq(task), IteratorTag());
}

template <typename T, typename ExPolicy>
void test_transform_reduce_binary_floating_point(ExPolicy policy)
{
    for (std::size_t size = 0; size <= 300; ++size)
    {
        std::vector<T> c(size);
        std::vector<T> d(size);
        for (std::size_t i = 0; i != size; ++i)
        {
            c[i] = static_cast<T>(std::rand() % 8);
            d[i] = static_cast<T>(std::rand() % 8);
        }
        T init = static_cast<T>(std::rand() % 8);

        T r = hpx::transform_reduce(
            policy, std::begin(c), std::end(c), std::begin(d), init);
        HPX_TEST_EQ(r,
            std::inner_product(
                std::begin(c), std::end(c), std::begin(d), init));

        r = hpx::transform_reduce(policy, std::begin(c), std::end(c),
            std::begin(d), init, std::plus<>(), std::multiplies<>());
        HPX_TEST_EQ(r,
            std::transform_reduce(std::begin(c), std::end(c), std::begin(d),
                init, std::plus<>(), std::multiplies<>()));
    }
}

// an element larger than one vector lane (HPX_LANE_SIZE bytes)
struct large_value
{
    double values[32] = {};

    large_value() = default;

    explicit large_value(double v)
    {
        values[0] = v;
        values[31] = v;
    }

    friend large_value operator+(large_value const& a, large_value const& b)
    {
        large_value r;
        for (std::size_t i = 0; i != 32; ++i)
            r.values[i] = a.values[i] + b.values[i];
        return r;
    }

    friend large_value operator*(large_value const& a, large_value const& b)
    {
        large_value r;
        for (std::size_t i = 0; i != 32; ++i)
            r.values[i] = a.values[i] * b.values[i];
        return r;
    }
};

template <typename ExPolicy>
void test_transform_reduce_binary_large_value(ExPolicy policy)
{
    for (std::size_t size = 0; size <= 40; ++size)
    {
        std::vector<large_value> c(size, large_value(2.0));
        std::vector<large_value> d(size, large_value(3.0));

        large_value r = hpx::transform_reduce(policy, std::begin(c),
            std::end(c), std::begin(d), large_value(1.0), std::plus<>(),
            std::multiplies<>());

        HPX_TEST_EQ(r.values[0], static_cast<double>(6 * size + 1));
        HPX_TEST_EQ(r.values[31], static_cast<double>(6 * size + 1));
        HPX_TEST_EQ(r.values[1], 0.0);
    }
}

// MSVC can't pass an over-aligned type by value (C2719), and transform_reduce
// takes init by value
#if !defined(HPX_MSVC)
// an over-aligned element type, counts how often it is used from a misaligned
// address
std::atomic<std::size_t> misaligned_count(0);

bool is_misaligned(void const* p, std::size_t alignment)
{
    return reinterpret_cast<std::uintptr_t>(p) % alignment != 0;
}

struct alignas(128) over_aligned_value
{
    double value = 0.0;

    over_aligned_value() = default;

    explicit over_aligned_value(double v)
      : value(v)
    {
    }

    friend over_aligned_value operator+(
        over_aligned_value const& a, over_aligned_value const& b)
    {
        if (is_misaligned(&a, alignof(over_aligned_value)) ||
            is_misaligned(&b, alignof(over_aligned_value)))
        {
            ++misaligned_count;
        }
        return over_aligned_value(a.value + b.value);
    }

    friend over_aligned_value operator*(
        over_aligned_value const& a, over_aligned_value const& b)
    {
        return over_aligned_value(a.value * b.value);
    }
};

template <typename ExPolicy>
void test_transform_reduce_binary_over_aligned(ExPolicy policy)
{
    for (std::size_t size = 0; size <= 40; ++size)
    {
        std::vector<over_aligned_value> c(size, over_aligned_value(2.0));
        std::vector<over_aligned_value> d(size, over_aligned_value(3.0));

        over_aligned_value r = hpx::transform_reduce(policy, std::begin(c),
            std::end(c), std::begin(d), over_aligned_value(1.0), std::plus<>(),
            std::multiplies<>());

        HPX_TEST_EQ(r.value, static_cast<double>(6 * size + 1));
    }
    HPX_TEST_EQ(misaligned_count.load(), static_cast<std::size_t>(0));
}
#endif

void transform_reduce_binary_test()
{
    using namespace hpx::execution;

    test_transform_reduce_binary<std::random_access_iterator_tag>();
    test_transform_reduce_binary<std::forward_iterator_tag>();

    test_transform_reduce_binary_floating_point<double>(unseq);
    test_transform_reduce_binary_floating_point<double>(par_unseq);
    test_transform_reduce_binary_floating_point<float>(unseq);
    test_transform_reduce_binary_floating_point<float>(par_unseq);

    test_transform_reduce_binary_large_value(unseq);
    test_transform_reduce_binary_large_value(par_unseq);
#if !defined(HPX_MSVC)
    test_transform_reduce_binary_over_aligned(unseq);
    test_transform_reduce_binary_over_aligned(par_unseq);
#endif
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    auto seed = static_cast<unsigned int>(std::time(nullptr));
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);

    transform_reduce_binary_test();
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
