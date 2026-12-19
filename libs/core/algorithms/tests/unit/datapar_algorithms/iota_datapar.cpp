//  Copyright (c) 2026 Anfsity
//  Copyright (c) 2026 Akshat Singh Rajawat
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#include <numeric>
#include <ranges>
#include <string>
#include <vector>

#include "../container_algorithms/test_utils.hpp"

template <bool Async = false, typename ExPolicy, typename T = int>
void test_iota_datapar(ExPolicy policy, T value = -10)
{
    for (std::size_t size : {0, 1, 2, 7, 17, 1025, 10007})
    {
        for (std::size_t offset : {0, 1, 3})
        {
            std::vector<T> actual(size + offset + 4, static_cast<T>(-999));
            std::vector<T> expected = actual;

            std::iota(expected.begin() + offset,
                expected.begin() + offset + size, value);

            if constexpr (Async)
            {
                hpx::iota(policy, actual.begin() + offset,
                    actual.begin() + offset + size, value)
                    .get();
            }
            else
            {
                hpx::iota(policy, actual.begin() + offset,
                    actual.begin() + offset + size, value);
            }

            HPX_TEST(actual == expected);
        }
    }
}

template <bool Async = false, typename ExPolicy>
void test_iota_range_datapar(ExPolicy policy)
{
    for (std::size_t size : {0, 1, 2, 17, 1025, 10007})
    {
        std::vector<int> actual(size + 5, -999);
        std::vector<int> expected = actual;

        auto first = actual.begin() + 1;
        auto last = first + size;

        std::iota(expected.begin() + 1, expected.begin() + 1 + size, -10);

        auto res = [&]() {
            auto range = std::ranges::subrange(first, last);
            if constexpr (Async)
            {
                return hpx::ranges::iota(policy, range, -10).get();
            }
            else
            {
                return hpx::ranges::iota(policy, range, -10);
            }
        }();

        HPX_TEST(res.out == last);
        HPX_TEST_EQ(res.value, -10 + static_cast<int>(size));
        HPX_TEST(actual == expected);
    }
}

template <typename ExPolicy, typename IteratorTag>
    requires(hpx::is_execution_policy_v<ExPolicy>)
void test_iota_range(ExPolicy policy, IteratorTag)
{
    using base_iterator = std::vector<int>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    std::vector<int> c(10007);

    // Test 1: Wrapping iterators inside a subrange
    auto res = hpx::ranges::iota(policy,
        std::ranges::subrange(iterator(std::begin(c)), iterator(std::end(c))),
        10);
    HPX_TEST(res.out == iterator(std::end(c)));
    HPX_TEST_EQ(res.value, 10017);

    std::size_t count = 0;
    int expected = 10;
    std::for_each(
        std::begin(c), std::end(c), [&count, &expected](int v) -> void {
            HPX_TEST_EQ(v, expected++);
            ++count;
        });
    HPX_TEST_EQ(count, c.size());

    // Test 2: Directly passing the container
    std::vector<int> c2(10007);
    auto res2 = hpx::ranges::iota(policy, c2, 100);
    HPX_TEST(res2.out == std::end(c2));
    HPX_TEST_EQ(res2.value, 10107);

    count = 0;
    expected = 100;
    std::for_each(
        std::begin(c2), std::end(c2), [&count, &expected](int v) -> void {
            HPX_TEST_EQ(v, expected++);
            ++count;
        });
    HPX_TEST_EQ(count, c2.size());
}

void iota_datapar_test()
{
    using namespace hpx::execution;

    test_iota_datapar(simd);
    test_iota_datapar(par_simd);
    test_iota_datapar(fixed_size_simd<1>);
    test_iota_datapar(fixed_size_simd<2>);
    test_iota_datapar(par_fixed_size_simd<2>);
    test_iota_datapar(par_fixed_size_simd<1>);

    test_iota_datapar<true>(simd(task));
    test_iota_datapar<true>(par_simd(task));
    test_iota_datapar<true>(fixed_size_simd<2>(task));
    test_iota_datapar<true>(par_fixed_size_simd<2>(task));

    // The final increment must remain representable.
    test_iota_datapar(simd, (std::numeric_limits<int>::max)() - 10007);
    test_iota_datapar(par_simd, (std::numeric_limits<int>::max)() - 10007);

    // Unsigned arithmetic must preserve wraparound.
    test_iota_datapar(simd, (std::numeric_limits<unsigned int>::max)() - 3);
    test_iota_datapar(par_simd, (std::numeric_limits<unsigned int>::max)() - 3);

    // Additional supported integral value types.
    test_iota_datapar(simd, -10L);
    test_iota_datapar(par_simd, -10L);
    test_iota_datapar(simd, -10LL);
    test_iota_datapar(par_simd, -10LL);
    test_iota_datapar(simd, 10UL);
    test_iota_datapar(par_simd, 10ULL);

    // Narrow integral types retain scalar increment semantics.
    test_iota_datapar(simd, static_cast<short>(-10));
    test_iota_datapar(par_simd, static_cast<short>(-10));
    test_iota_datapar(
        simd, static_cast<short>((std::numeric_limits<short>::max)() - 3));
    test_iota_datapar(
        par_simd, static_cast<short>((std::numeric_limits<short>::max)() - 3));

    test_iota_range_datapar(simd);
    test_iota_range_datapar(par_simd);
    test_iota_range_datapar(fixed_size_simd<2>);
    test_iota_range_datapar(par_fixed_size_simd<2>);

    test_iota_range_datapar<true>(simd(task));
    test_iota_range_datapar<true>(par_simd(task));

    // Non-contiguous iterator fallback.
    test_iota_range(simd, std::forward_iterator_tag());
    test_iota_range(par_simd, std::forward_iterator_tag());
    test_iota_range(par_simd, std::random_access_iterator_tag());
}

int hpx_main()
{
    iota_datapar_test();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
