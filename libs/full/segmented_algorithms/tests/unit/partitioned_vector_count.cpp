//  Copyright (c) 2026 Ekansh Chawla
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Distributed (segmented) count/count_if coverage. The segmented
// implementations live in segmented_algorithms/count.hpp but had no unit test;
// these exercise whole ranges, ranges that start/end inside a partition, a
// range confined to one partition, and an empty range, under all policies.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_count.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <vector>

namespace {

    constexpr int modulus = 7;

    int value_at(std::size_t i)
    {
        return static_cast<int>(i % modulus);
    }

    std::ptrdiff_t expected_count(
        std::ptrdiff_t first, std::ptrdiff_t last, int value)
    {
        std::ptrdiff_t count = 0;
        for (std::ptrdiff_t i = first; i != last; ++i)
        {
            if (value_at(static_cast<std::size_t>(i)) == value)
            {
                ++count;
            }
        }
        return count;
    }

    std::ptrdiff_t expected_count_if(std::ptrdiff_t first, std::ptrdiff_t last)
    {
        std::ptrdiff_t count = 0;
        for (std::ptrdiff_t i = first; i != last; ++i)
        {
            if (value_at(static_cast<std::size_t>(i)) % 2 == 0)
            {
                ++count;
            }
        }
        return count;
    }

    struct is_even
    {
        bool operator()(int value) const
        {
            return value % 2 == 0;
        }
    };

    template <typename ExPolicy>
    void test_count(ExPolicy&& policy, hpx::partitioned_vector<int>& values,
        std::ptrdiff_t first, std::ptrdiff_t last, int value)
    {
        auto const got = hpx::count(
            policy, values.begin() + first, values.begin() + last, value);
        HPX_TEST_EQ(static_cast<std::ptrdiff_t>(got),
            expected_count(first, last, value));
    }

    template <typename ExPolicy>
    void test_count_async(ExPolicy&& policy,
        hpx::partitioned_vector<int>& values, std::ptrdiff_t first,
        std::ptrdiff_t last, int value)
    {
        auto const got = hpx::count(
            policy, values.begin() + first, values.begin() + last, value)
                             .get();
        HPX_TEST_EQ(static_cast<std::ptrdiff_t>(got),
            expected_count(first, last, value));
    }

    void test_count_if_no_policy(hpx::partitioned_vector<int>& values,
        std::ptrdiff_t first, std::ptrdiff_t last)
    {
        auto const got = hpx::count_if(
            values.begin() + first, values.begin() + last, is_even());
        HPX_TEST_EQ(
            static_cast<std::ptrdiff_t>(got), expected_count_if(first, last));
    }

    template <typename ExPolicy>
    void test_count_if(ExPolicy&& policy, hpx::partitioned_vector<int>& values,
        std::ptrdiff_t first, std::ptrdiff_t last)
    {
        auto const got = hpx::count_if(
            policy, values.begin() + first, values.begin() + last, is_even());
        HPX_TEST_EQ(
            static_cast<std::ptrdiff_t>(got), expected_count_if(first, last));
    }

    template <typename ExPolicy>
    void test_count_if_async(ExPolicy&& policy,
        hpx::partitioned_vector<int>& values, std::ptrdiff_t first,
        std::ptrdiff_t last)
    {
        auto const got = hpx::count_if(
            policy, values.begin() + first, values.begin() + last, is_even())
                             .get();
        HPX_TEST_EQ(
            static_cast<std::ptrdiff_t>(got), expected_count_if(first, last));
    }

    void test_count_no_policy(hpx::partitioned_vector<int>& values,
        std::ptrdiff_t first, std::ptrdiff_t last, int value)
    {
        auto const got =
            hpx::count(values.begin() + first, values.begin() + last, value);
        HPX_TEST_EQ(static_cast<std::ptrdiff_t>(got),
            expected_count(first, last, value));
    }

    void run_all_policies(hpx::partitioned_vector<int>& values,
        std::ptrdiff_t first, std::ptrdiff_t last, int value)
    {
        test_count_no_policy(values, first, last, value);
        test_count(hpx::execution::seq, values, first, last, value);
        test_count(hpx::execution::par, values, first, last, value);
        test_count_async(hpx::execution::seq(hpx::execution::task), values,
            first, last, value);
        test_count_async(hpx::execution::par(hpx::execution::task), values,
            first, last, value);

        test_count_if_no_policy(values, first, last);
        test_count_if(hpx::execution::seq, values, first, last);
        test_count_if(hpx::execution::par, values, first, last);
        test_count_if_async(
            hpx::execution::seq(hpx::execution::task), values, first, last);
        test_count_if_async(
            hpx::execution::par(hpx::execution::task), values, first, last);
    }

    void count_tests(std::vector<hpx::id_type> const& localities)
    {
        std::size_t const num = 1000;
        hpx::partitioned_vector<int> values(
            num, 0, hpx::container_layout(localities));
        for (std::size_t i = 0; i != num; ++i)
        {
            values[i] = value_at(i);
        }

        auto const n = static_cast<std::ptrdiff_t>(num);

        // Whole range, spanning every partition boundary.
        run_all_policies(values, 0, n, 3);

        // Range that starts and ends inside a partition.
        run_all_policies(values, 1, n - 2, 3);

        // Range confined to a single partition.
        run_all_policies(values, 5, 9, 6);

        // Empty range.
        run_all_policies(values, 3, 3, 3);

        // Value that does not occur.
        run_all_policies(values, 0, n, 42);
    }

}    // namespace

int main()
{
    std::vector<hpx::id_type> localities = hpx::find_all_localities();
    count_tests(localities);
    return hpx::util::report_errors();
}
#endif
