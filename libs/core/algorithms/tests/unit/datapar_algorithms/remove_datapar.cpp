//  Copyright (c) 2026 Bhoomish Gupta
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::remove with the datapar kernels (it compares with its value): the
// vectorpack policies and the others, element types of several widths,
// unaligned ranges, contiguous, random access and forward iterators, ranges
// with no, some and all elements removed, and a value of another type

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

#include "../algorithms/test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
unsigned int seed = static_cast<unsigned int>(std::time(nullptr));

// contiguous_tag: the iterators of the vector (contiguous, the kernels take
// them), test_iterator with the category of the tag otherwise
struct contiguous_tag
{
};

template <typename IteratorTag, typename Iter>
auto make_iterator(Iter it)
{
    if constexpr (std::is_same_v<IteratorTag, contiguous_tag>)
    {
        return it;
    }
    else
    {
        return test::test_iterator<Iter, IteratorTag>(it);
    }
}

template <typename IteratorTag, typename Iter>
auto base_iterator(Iter it)
{
    if constexpr (std::is_same_v<IteratorTag, contiguous_tag>)
    {
        return it;
    }
    else
    {
        return it.base();
    }
}

// values 0 to max_value
template <typename T>
std::vector<T> random_values(std::size_t size, int max_value)
{
    std::mt19937 gen(seed);
    std::uniform_int_distribution<int> dist(0, max_value);

    std::vector<T> c(size);
    std::generate(
        c.begin(), c.end(), [&] { return static_cast<T>(dist(gen)); });
    return c;
}

std::vector<std::size_t> const sizes = {0, 1, 3, 37, 1003, 100003};

// the remaining elements are compared with those of std::remove, the
// returned iterator with its end
template <typename T, typename IteratorTag, typename ExPolicy, typename V>
void test_remove(ExPolicy const& policy, int max_value, V const& value)
{
    for (std::size_t const size : sizes)
    {
        for (std::size_t offset = 0; offset != 3; ++offset)
        {
            std::vector<T> c = random_values<T>(size + offset, max_value);
            std::vector<T> expected = c;
            auto const expected_end =
                std::remove(expected.begin() + offset, expected.end(), value);

            auto result = hpx::remove(policy,
                make_iterator<IteratorTag>(c.begin() + offset),
                make_iterator<IteratorTag>(c.end()), value);
            if constexpr (hpx::traits::is_future_v<decltype(result)>)
            {
                auto const end = base_iterator<IteratorTag>(result.get());
                HPX_TEST(end - c.begin() == expected_end - expected.begin());
            }
            else
            {
                auto const end = base_iterator<IteratorTag>(result);
                HPX_TEST(end - c.begin() == expected_end - expected.begin());
            }
            HPX_TEST(std::equal(expected.begin(), expected_end, c.begin()));
        }
    }
}

template <typename T, typename IteratorTag, typename ExPolicy>
void test_remove(ExPolicy const& policy)
{
    // some elements removed, none, all
    test_remove<T, IteratorTag>(policy, 3, T(2));
    test_remove<T, IteratorTag>(policy, 1, T(2));
    test_remove<T, IteratorTag>(policy, 0, T(0));

    // a value of another type: compared as given, not converted first (no
    // integer equals 2.5); float elements compared to a double would only be
    // promoted
    if constexpr (std::is_integral_v<T>)
    {
        test_remove<T, IteratorTag>(policy, 3, 2.5);
    }
}

template <typename T, typename IteratorTag>
void test_remove()
{
    using namespace hpx::execution;

    test_remove<T, IteratorTag>(seq);
    test_remove<T, IteratorTag>(par);
    test_remove<T, IteratorTag>(simd);
    test_remove<T, IteratorTag>(par_simd);

    test_remove<T, IteratorTag>(par(task));
    test_remove<T, IteratorTag>(simd(task));
    test_remove<T, IteratorTag>(par_simd(task));

    test_remove<T, IteratorTag>(par_fixed_size_simd<2>);
}

template <typename T>
void test_remove()
{
    test_remove<T, contiguous_tag>();
    test_remove<T, std::random_access_iterator_tag>();
    test_remove<T, std::forward_iterator_tag>();
}

// remove compares with its value: seq and par take the kernels as well where
// the backend has fast pack operations that compress
static_assert(hpx::parallel::detail::datapar_bound_comparison_v<
    hpx::parallel::detail::compare_to<int>, int>);
static_assert(!hpx::parallel::detail::datapar_bound_comparison_v<
    hpx::parallel::detail::compare_to<double>, int>);

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.contains("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;

    test_remove<std::int8_t>();
    test_remove<std::int16_t>();
    test_remove<int>();
    test_remove<std::int64_t>();
    test_remove<float>();
    test_remove<double>();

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

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
