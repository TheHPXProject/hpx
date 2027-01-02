//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <stdexcept>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

namespace {

    struct throwing_compare
    {
        bool operator()(int, int) const
        {
            throw std::runtime_error("set_difference comparison failed");
        }
    };

    void assign(
        hpx::partitioned_vector<int>& range, std::vector<int> const& values)
    {
        for (std::size_t index = 0; index != values.size(); ++index)
        {
            range[index] = values[index];
        }
    }

    void check_result(hpx::partitioned_vector<int> const& output,
        std::vector<int> const& expected)
    {
        for (std::size_t index = 0; index != output.size(); ++index)
        {
            int const value = index < expected.size() ? expected[index] : -1;
            HPX_TEST_EQ(static_cast<int>(output[index]), value);
        }
    }

    template <typename ExPolicy>
    void test_policy(
        ExPolicy policy, std::vector<hpx::id_type> const& localities)
    {
        // Equal keys cross partition boundaries in both input ranges.
        hpx::partitioned_vector<int> first(8,
            hpx::explicit_container_layout(
                {2, 3, 3}, {localities[0], localities[1], localities[0]}));
        hpx::partitioned_vector<int> second(4,
            hpx::explicit_container_layout(
                {1, 2, 1}, {localities[1], localities[0], localities[1]}));
        hpx::partitioned_vector<int> output(8, -1,
            hpx::explicit_container_layout(
                {3, 5}, {localities[1], localities[0]}));

        std::vector<int> const first_values{1, 2, 2, 2, 3, 4, 4, 8};
        std::vector<int> const second_values{2, 2, 4, 5};
        std::vector<int> const expected{1, 2, 3, 4, 8};
        assign(first, first_values);
        assign(second, second_values);

        auto end = hpx::set_difference(policy, first.begin(), first.end(),
            second.begin(), second.end(), output.begin());
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            HPX_TEST(end.get() ==
                std::next(output.begin(),
                    static_cast<std::ptrdiff_t>(expected.size())));
        }
        else
        {
            HPX_TEST(end ==
                std::next(output.begin(),
                    static_cast<std::ptrdiff_t>(expected.size())));
        }
        check_result(output, expected);

        for (std::size_t index = 0; index != first.size(); ++index)
        {
            HPX_TEST_EQ(static_cast<int>(first[index]), first_values[index]);
        }

        // A second invocation checks the empty-output case.
        auto empty = hpx::set_difference(policy, second.begin(), second.end(),
            second.begin(), second.end(), output.begin());
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            HPX_TEST(empty.get() == output.begin());
        }
        else
        {
            HPX_TEST(empty == output.begin());
        }
    }

    void test_without_policy(std::vector<hpx::id_type> const& localities)
    {
        hpx::partitioned_vector<int> first(5,
            hpx::explicit_container_layout(
                {2, 3}, {localities[0], localities[1]}));
        hpx::partitioned_vector<int> second(3,
            hpx::explicit_container_layout(
                {1, 2}, {localities[1], localities[0]}));
        hpx::partitioned_vector<int> output(5, -1,
            hpx::explicit_container_layout(
                {3, 2}, {localities[1], localities[0]}));

        assign(first, {9, 7, 7, 4, 1});
        assign(second, {7, 4, 2});
        HPX_TEST(hpx::set_difference(first.begin(), first.end(), second.begin(),
                     second.end(), output.begin(),
                     std::greater<>{}) == output.begin() + 3);
        check_result(output, {9, 7, 1});

        assign(output, {-1, -1, -1, -1, -1});
        auto result = hpx::ranges::set_difference(first.begin(), first.end(),
            second.begin(), second.end(), output.begin(), std::greater<>{});
        HPX_TEST(result.in == first.end());
        HPX_TEST(result.out == output.begin() + 3);
        check_result(output, {9, 7, 1});

        auto empty = hpx::ranges::set_difference(first.begin(), first.begin(),
            second.begin(), second.end(), output.begin(), std::greater<>{});
        HPX_TEST(empty.in == first.begin());
        HPX_TEST(empty.out == output.begin());

        assign(first, {10, 20, 20, 30, 40});
        assign(second, {20, 30, 50});
        assign(output, {-1, -1, -1, -1, -1});
        auto project = [](int value) { return value / 10; };
        auto projected = hpx::ranges::set_difference(first.begin(), first.end(),
            second.begin(), second.end(), output.begin(), hpx::ranges::less{},
            project, project);
        HPX_TEST(projected.in == first.end());
        HPX_TEST(projected.out == output.begin() + 3);
        check_result(output, {10, 20, 40});
    }

    template <typename ExPolicy>
    void test_unbalanced_duplicates(
        ExPolicy policy, std::vector<hpx::id_type> const& localities)
    {
        std::vector<int> const first_values{
            0, 1, 1, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4, 5, 5, 6, 7, 7};
        std::vector<int> const second_values{
            1, 1, 2, 3, 3, 4, 5, 5, 5, 7, 7, 8, 8};
        hpx::partitioned_vector<int> first(first_values.size(),
            hpx::explicit_container_layout({1, 1, 10, 6},
                {localities[0], localities[1], localities[0], localities[1]}));
        hpx::partitioned_vector<int> second(second_values.size(),
            hpx::explicit_container_layout({1, 1, 1, 7, 3},
                {localities[1], localities[0], localities[1], localities[0],
                    localities[1]}));
        hpx::partitioned_vector<int> output(first_values.size() + 2, -1,
            hpx::explicit_container_layout({1, 5, 1, 13},
                {localities[1], localities[0], localities[1], localities[0]}));
        assign(first, first_values);
        assign(second, second_values);

        std::vector<int> expected(output.size(), -1);
        auto const expected_end = std::set_difference(first_values.begin(),
            first_values.end(), second_values.begin(), second_values.end(),
            expected.begin() + 2);
        auto const count = std::distance(expected.begin() + 2, expected_end);
        auto end = hpx::set_difference(policy, first.begin(), first.end(),
            second.begin(), second.end(), output.begin() + 2);
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
            HPX_TEST(end.get() == output.begin() + 2 + count);
        else
            HPX_TEST(end == output.begin() + 2 + count);

        for (std::size_t index = 0; index != output.size(); ++index)
            HPX_TEST_EQ(static_cast<int>(output[index]), expected[index]);
    }

    void test_exception(std::vector<hpx::id_type> const& localities)
    {
        hpx::partitioned_vector<int> first(4,
            hpx::explicit_container_layout(
                {2, 2}, {localities[0], localities[1]}));
        hpx::partitioned_vector<int> second(4,
            hpx::explicit_container_layout(
                {2, 2}, {localities[1], localities[0]}));
        hpx::partitioned_vector<int> output(4, -1,
            hpx::explicit_container_layout(
                {2, 2}, {localities[1], localities[0]}));
        assign(first, {1, 3, 5, 7});
        assign(second, {0, 2, 4, 6});

        auto result =
            hpx::set_difference(hpx::execution::par(hpx::execution::task),
                first.begin(), first.end(), second.begin(), second.end(),
                output.begin(), throwing_compare{});
        bool caught = false;
        try
        {
            result.get();
        }
        catch (hpx::exception_list const&)
        {
            caught = true;
        }
        HPX_TEST(caught);
    }

    void test_duplicate_block_boundary(
        std::vector<hpx::id_type> const& localities)
    {
        // One equivalence class spans partition and 16K transfer boundaries.
        hpx::partitioned_vector<int> first(16400, 7,
            hpx::explicit_container_layout({8192, 8190, 18},
                {localities[0], localities[1], localities[0]}));
        hpx::partitioned_vector<int> second(8200, 7,
            hpx::explicit_container_layout({4096, 4088, 16},
                {localities[1], localities[0], localities[1]}));
        hpx::partitioned_vector<int> output(16400, -1,
            hpx::explicit_container_layout({8192, 8192, 16},
                {localities[1], localities[0], localities[1]}));

        auto const end = hpx::set_difference(hpx::execution::par, first.begin(),
            first.end(), second.begin(), second.end(), output.begin());
        HPX_TEST(end == output.begin() + 8200);

        std::vector<std::size_t> positions(output.size());
        std::iota(positions.begin(), positions.end(), std::size_t{0});
        auto const actual = output.get_values(hpx::launch::sync, positions);
        std::vector<int> expected(output.size(), -1);
        std::fill_n(expected.begin(), 8200, 7);
        HPX_TEST(actual == expected);
    }
}    // namespace

int main()
{
    auto const localities = hpx::find_all_localities();
    HPX_TEST(localities.size() >= 2);
    if (localities.size() < 2)
    {
        return hpx::util::report_errors();
    }

    test_without_policy(localities);
    test_policy(hpx::execution::seq, localities);
    test_policy(hpx::execution::par, localities);
    test_policy(hpx::execution::seq(hpx::execution::task), localities);
    test_policy(hpx::execution::par(hpx::execution::task), localities);
    test_unbalanced_duplicates(hpx::execution::seq, localities);
    test_unbalanced_duplicates(hpx::execution::par, localities);
    test_unbalanced_duplicates(
        hpx::execution::par(hpx::execution::task), localities);
    test_exception(localities);
    test_duplicate_block_boundary(localities);
    return hpx::util::report_errors();
}
