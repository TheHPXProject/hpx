//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <type_traits>
#include <vector>

HPX_REGISTER_PARTITIONED_VECTOR(bool);

namespace {

    void assign_values(hpx::partitioned_vector<int>& destination,
        std::vector<int> const& values)
    {
        auto const sizes = destination.get_partition_sizes();
        std::vector<hpx::future<void>> operations;
        std::vector<std::size_t> const all_positions;
        auto first = values.begin();
        for (std::size_t index = 0; index != sizes.size(); ++index)
        {
            auto last =
                std::next(first, static_cast<std::ptrdiff_t>(sizes[index]));
            operations.push_back(destination.set_values(
                index, all_positions, std::vector<int>(first, last)));
            first = last;
        }
        hpx::wait_all(operations);
        for (auto& operation : operations)
        {
            operation.get();
        }
    }

    std::vector<int> collect_values(hpx::partitioned_vector<int> const& source)
    {
        auto const sizes = source.get_partition_sizes();
        std::vector<hpx::future<std::vector<int>>> operations;
        for (std::size_t index = 0; index != sizes.size(); ++index)
        {
            operations.push_back(source.get_values(index));
        }
        hpx::wait_all(operations);
        std::vector<int> values;
        for (auto& operation : operations)
        {
            auto part = operation.get();
            values.insert(values.end(), part.begin(), part.end());
        }
        return values;
    }

    hpx::partitioned_vector<int> make_vector(std::vector<int> const& values,
        std::vector<std::size_t> const& sizes,
        std::vector<hpx::id_type> const& owners)
    {
        HPX_TEST_EQ(std::accumulate(sizes.begin(), sizes.end(), std::size_t{0}),
            values.size());
        hpx::partitioned_vector<int> result(
            values.size(), hpx::explicit_container_layout(sizes, owners));
        assign_values(result, values);
        return result;
    }

    template <typename Policy, typename Result>
    auto complete(Policy, Result&& result)
    {
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
        {
            return result.get();
        }
        else
        {
            return result;
        }
    }

    template <typename Policy, typename Compare>
    void test_case(Policy policy, Compare compare, std::vector<int> const& left,
        std::vector<int> const& right, std::size_t left_begin,
        std::size_t left_end, std::size_t right_begin, std::size_t right_end)
    {
        auto const localities = hpx::find_all_localities();
        auto source1 =
            make_vector(left, {left.size() / 2, left.size() - left.size() / 2},
                {localities[0], localities[1]});
        auto source2 = make_vector(right,
            {right.size() / 2, right.size() - right.size() / 2},
            {localities[1], localities[0]});
        std::vector<int> const guards(
            (std::min) (left.size(), right.size()) + 5, -99);
        auto destination = make_vector(
            guards, {3, guards.size() - 3}, {localities[1], localities[0]});

        auto expected = guards;
        auto expected_end = std::set_intersection(
            left.begin() + static_cast<std::ptrdiff_t>(left_begin),
            left.begin() + static_cast<std::ptrdiff_t>(left_end),
            right.begin() + static_cast<std::ptrdiff_t>(right_begin),
            right.begin() + static_cast<std::ptrdiff_t>(right_end),
            expected.begin() + 2, compare);
        auto const count = std::distance(expected.begin() + 2, expected_end);

        auto output = destination.begin() + 2;
        auto result = complete(policy,
            hpx::set_intersection(policy,
                source1.cbegin() + static_cast<std::ptrdiff_t>(left_begin),
                source1.cbegin() + static_cast<std::ptrdiff_t>(left_end),
                source2.cbegin() + static_cast<std::ptrdiff_t>(right_begin),
                source2.cbegin() + static_cast<std::ptrdiff_t>(right_end),
                output, compare));
        HPX_TEST(result == output + count);
        HPX_TEST(collect_values(destination) == expected);

        assign_values(destination, guards);
        auto range_result = complete(policy,
            hpx::ranges::set_intersection(policy,
                source1.cbegin() + static_cast<std::ptrdiff_t>(left_begin),
                source1.cbegin() + static_cast<std::ptrdiff_t>(left_end),
                source2.cbegin() + static_cast<std::ptrdiff_t>(right_begin),
                source2.cbegin() + static_cast<std::ptrdiff_t>(right_end),
                output, compare));
        HPX_TEST(range_result.in1 ==
            source1.cbegin() + static_cast<std::ptrdiff_t>(left_end));
        HPX_TEST(range_result.in2 ==
            source2.cbegin() + static_cast<std::ptrdiff_t>(right_end));
        HPX_TEST(range_result.out == output + count);
        HPX_TEST(collect_values(destination) == expected);

        HPX_TEST(collect_values(source1) == left);
        HPX_TEST(collect_values(source2) == right);
    }

    template <typename Policy>
    void test_policy(Policy policy)
    {
        // Equal-key groups cross both input partition boundaries.
        std::vector<int> const left{1, 2, 2, 2, 2, 2, 3, 5, 7, 9};
        std::vector<int> const right{0, 2, 2, 2, 2, 2, 4, 5, 8, 10};
        test_case(policy, std::less<>{}, left, right, 0, 10, 0, 10);
        test_case(policy, std::less<>{}, left, right, 1, 8, 2, 9);
        test_case(policy, std::less<>{}, left, right, 0, 5, 0, 5);
        test_case(policy, std::less<>{}, left, right, 0, 5, 0, 10);
        test_case(policy, std::less<>{}, left, right, 4, 4, 0, 10);
        test_case(policy, std::less<>{}, left, right, 0, 10, 6, 6);
        test_case(policy, std::less<>{}, left, right, 4, 4, 6, 6);
        test_case(
            policy, std::less<>{}, {1, 3, 5, 7}, {2, 4, 6, 8}, 0, 4, 0, 4);

        std::vector<int> const descending_left{9, 7, 7, 5, 3, 2, 2, 1};
        std::vector<int> const descending_right{10, 8, 7, 7, 6, 2, 2, 0};
        test_case(policy, std::greater<>{}, descending_left, descending_right,
            0, 8, 0, 8);
    }

    void test_block_boundary_and_no_policy()
    {
        std::vector<int> left(18000);
        std::iota(left.begin(), left.end(), 0);
        test_case(hpx::execution::seq, std::less<>{}, left, left, 0,
            left.size(), 0, left.size());

        auto const localities = hpx::find_all_localities();
        auto source1 =
            make_vector({1, 2, 2, 3}, {2, 2}, {localities[0], localities[1]});
        auto source2 =
            make_vector({0, 2, 2, 4}, {2, 2}, {localities[1], localities[0]});
        auto destination = make_vector(
            {-1, -1, -1, -1}, {2, 2}, {localities[0], localities[1]});
        auto end = hpx::set_intersection(source1.cbegin(), source1.cend(),
            source2.cbegin(), source2.cend(), destination.begin());
        HPX_TEST(end == destination.begin() + 2);
        HPX_TEST(
            collect_values(destination) == (std::vector<int>{2, 2, -1, -1}));
        auto empty_end = hpx::set_intersection(source1.cend(), source1.cend(),
            source2.cbegin(), source2.cend(), destination.end());
        HPX_TEST(empty_end == destination.end());

        auto projected_source = make_vector(
            {11, 21, 22, 31}, {2, 2}, {localities[0], localities[1]});
        auto projected_source2 =
            make_vector({1, 2, 2, 4}, {2, 2}, {localities[1], localities[0]});
        assign_values(destination, {-1, -1, -1, -1});
        auto projected = hpx::ranges::set_intersection(
            hpx::execution::par, projected_source.cbegin(),
            projected_source.cend(), projected_source2.cbegin(),
            projected_source2.cend(), destination.begin(), std::less<>{},
            [](int value) { return value / 10; }, hpx::identity_v);
        HPX_TEST(projected.out == destination.begin() + 3);
        HPX_TEST(
            collect_values(destination) == (std::vector<int>{11, 21, 22, -1}));
    }

    void test_large_equal_group()
    {
        auto const localities = hpx::find_all_localities();
        constexpr std::size_t left_size = 16400;
        constexpr std::size_t right_size = 8200;
        hpx::partitioned_vector<int> left(left_size, 7,
            hpx::explicit_container_layout({8180, 8200, 20},
                {localities[0], localities[1], localities[0]}));
        hpx::partitioned_vector<int> right(right_size, 7,
            hpx::explicit_container_layout({4096, 4096, 8},
                {localities[1], localities[0], localities[1]}));
        hpx::partitioned_vector<int> output(right_size + 3, -1,
            hpx::explicit_container_layout({1, 4096, 4106},
                {localities[1], localities[0], localities[1]}));

        std::vector<int> const left_values(left_size, 7);
        std::vector<int> const right_values(right_size, 7);
        std::vector<int> expected(output.size(), -1);
        auto const expected_end =
            std::set_intersection(left_values.begin(), left_values.end(),
                right_values.begin(), right_values.end(), expected.begin() + 2);
        auto const count = std::distance(expected.begin() + 2, expected_end);

        auto end = hpx::set_intersection(hpx::execution::par, left.cbegin(),
            left.cend(), right.cbegin(), right.cend(), output.begin() + 2);
        HPX_TEST(end == output.begin() + 2 + count);
        HPX_TEST(collect_values(output) == expected);
    }

    void test_bool_values()
    {
        auto const localities = hpx::find_all_localities();
        std::vector<bool> const left_values{false, false, true, true};
        std::vector<bool> const right_values{false, true, true, true};
        hpx::partitioned_vector<bool> left(left_values.cbegin(),
            left_values.cend(),
            hpx::explicit_container_layout(
                {2, 2}, {localities[0], localities[1]}));
        hpx::partitioned_vector<bool> right(right_values.cbegin(),
            right_values.cend(),
            hpx::explicit_container_layout(
                {1, 3}, {localities[1], localities[0]}));
        hpx::partitioned_vector<bool> output(6, true,
            hpx::explicit_container_layout(
                {1, 2, 3}, {localities[0], localities[1], localities[0]}));

        std::vector<bool> expected(6, true);
        auto const expected_end =
            std::set_intersection(left_values.begin(), left_values.end(),
                right_values.begin(), right_values.end(), expected.begin() + 1);
        auto const count = std::distance(expected.begin() + 1, expected_end);
        auto end = hpx::set_intersection(hpx::execution::par, left.cbegin(),
            left.cend(), right.cbegin(), right.cend(), output.begin() + 1);
        HPX_TEST(end == output.begin() + 1 + count);

        std::vector<bool> actual;
        for (std::size_t part = 0; part != output.get_partition_sizes().size();
            ++part)
        {
            auto values = output.get_values(part).get();
            actual.insert(actual.end(), values.begin(), values.end());
        }
        HPX_TEST(actual == expected);
    }
}    // namespace

int main()
{
    if (hpx::find_all_localities().size() < 2)
    {
        return hpx::util::report_errors();
    }

    test_policy(hpx::execution::seq);
    test_policy(hpx::execution::par);
    test_policy(hpx::execution::seq(hpx::execution::task));
    test_policy(hpx::execution::par(hpx::execution::task));
    test_block_boundary_and_no_policy();
    test_large_equal_group();
    test_bool_values();
    return hpx::util::report_errors();
}

#endif
