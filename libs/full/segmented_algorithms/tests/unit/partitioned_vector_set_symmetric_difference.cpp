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
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace {
    struct throwing_compare
    {
        bool operator()(int left, int right) const
        {
            if (left == 4 || right == 4)
                throw std::runtime_error("expected comparison error");
            return left < right;
        }
    };

    void assign_values(hpx::partitioned_vector<int>& destination,
        std::vector<int> const& values)
    {
        auto sizes = destination.get_partition_sizes();
        std::vector<hpx::future<void>> operations;
        auto first = values.begin();
        std::vector<std::size_t> const positions;
        for (std::size_t partition = 0; partition != sizes.size(); ++partition)
        {
            auto last =
                std::next(first, static_cast<std::ptrdiff_t>(sizes[partition]));
            operations.push_back(destination.set_values(
                partition, positions, std::vector<int>(first, last)));
            first = last;
        }
        for (auto& operation : operations)
            operation.get();
    }

    std::vector<int> collect_values(hpx::partitioned_vector<int> const& values)
    {
        std::vector<int> result;
        for (std::size_t partition = 0;
            partition != values.get_partition_sizes().size(); ++partition)
        {
            auto block = values.get_values(partition).get();
            result.insert(result.end(), block.begin(), block.end());
        }
        return result;
    }

    template <typename Policy>
    void run_case(Policy policy, std::vector<int> const& first_values,
        std::vector<int> const& second_values,
        std::vector<hpx::id_type> const& localities)
    {
        auto const first_sizes =
            std::vector<std::size_t>{2, 1, first_values.size() - 3};
        auto const second_sizes =
            std::vector<std::size_t>{1, 2, second_values.size() - 3};
        auto const output_sizes = std::vector<std::size_t>{
            3, 1, first_values.size() + second_values.size() - 4};
        auto owners1 = std::vector<hpx::id_type>{
            localities[0], localities[1], localities[0]};
        auto owners2 = std::vector<hpx::id_type>{
            localities[1], localities[0], localities[1]};
        auto owners_out = std::vector<hpx::id_type>{
            localities[1], localities[0], localities[1]};

        hpx::partitioned_vector<int> first(first_values.size(),
            hpx::explicit_container_layout(first_sizes, owners1));
        hpx::partitioned_vector<int> second(second_values.size(),
            hpx::explicit_container_layout(second_sizes, owners2));
        hpx::partitioned_vector<int> output(first.size() + second.size(), -1,
            hpx::explicit_container_layout(output_sizes, owners_out));
        assign_values(first, first_values);
        assign_values(second, second_values);

        std::vector<int> expected(first.size() + second.size(), -1);
        auto expected_end = std::set_symmetric_difference(first_values.begin(),
            first_values.end(), second_values.begin(), second_values.end(),
            expected.begin());
        std::size_t const count = static_cast<std::size_t>(
            std::distance(expected.begin(), expected_end));

        auto result = hpx::set_symmetric_difference(policy, first.begin(),
            first.end(), second.begin(), second.end(), output.begin());
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            HPX_TEST(result.get() ==
                std::next(output.begin(), static_cast<std::ptrdiff_t>(count)));
        else
            HPX_TEST(result ==
                std::next(output.begin(), static_cast<std::ptrdiff_t>(count)));
        HPX_TEST(collect_values(output) == expected);
    }

    void run_ranges_case(std::vector<hpx::id_type> const& localities)
    {
        auto layout = hpx::explicit_container_layout(
            {2, 2}, {localities[0], localities[1]});
        hpx::partitioned_vector<int> first(4, layout);
        hpx::partitioned_vector<int> second(4, layout);
        hpx::partitioned_vector<int> output(8, -1,
            hpx::explicit_container_layout(
                {3, 5}, {localities[1], localities[0]}));
        assign_values(first, {10, 20, 20, 40});
        assign_values(second, {11, 20, 30, 40});

        auto project = [](int value) { return value / 10; };
        auto result = hpx::ranges::set_symmetric_difference(first.begin(),
            first.end(), second.begin(), second.end(), output.begin(),
            hpx::ranges::less{}, project, project);
        HPX_TEST(result.in1 == first.end());
        HPX_TEST(result.in2 == second.end());
        HPX_TEST(result.out == std::next(output.begin(), 2));
        HPX_TEST(collect_values(output) ==
            std::vector<int>({20, 30, -1, -1, -1, -1, -1, -1}));

        assign_values(output, std::vector<int>(8, -1));
        auto end = hpx::set_symmetric_difference(first.begin(), first.end(),
            second.begin(), second.end(), output.begin());
        HPX_TEST(end == std::next(output.begin(), 4));
        HPX_TEST(collect_values(output) ==
            std::vector<int>({10, 11, 20, 30, -1, -1, -1, -1}));

        assign_values(first, {9, 8, 8, 4});
        assign_values(second, {10, 8, 6, 4});
        assign_values(output, std::vector<int>(8, -1));
        auto descending_end = hpx::set_symmetric_difference(hpx::execution::par,
            first.begin(), first.end(), second.begin(), second.end(),
            output.begin(), std::greater<int>{});
        HPX_TEST(descending_end == std::next(output.begin(), 4));
        HPX_TEST(collect_values(output) ==
            std::vector<int>({10, 9, 8, 6, -1, -1, -1, -1}));
    }

    void run_exception_case(std::vector<hpx::id_type> const& localities)
    {
        auto layout = hpx::explicit_container_layout(
            {2, 2}, {localities[0], localities[1]});
        hpx::partitioned_vector<int> first(4, layout);
        hpx::partitioned_vector<int> second(4, layout);
        hpx::partitioned_vector<int> output(8, -1,
            hpx::explicit_container_layout(
                {3, 5}, {localities[1], localities[0]}));
        assign_values(first, {1, 2, 4, 6});
        assign_values(second, {0, 3, 5, 7});

        auto result = hpx::set_symmetric_difference(
            hpx::execution::par(hpx::execution::task), first.begin(),
            first.end(), second.begin(), second.end(), output.begin(),
            throwing_compare{});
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

    void run_subrange_case(std::vector<hpx::id_type> const& localities)
    {
        hpx::partitioned_vector<int> first(5,
            hpx::explicit_container_layout(
                {2, 3}, {localities[0], localities[1]}));
        hpx::partitioned_vector<int> second(4,
            hpx::explicit_container_layout(
                {1, 3}, {localities[1], localities[0]}));
        hpx::partitioned_vector<int> output(8, -1,
            hpx::explicit_container_layout(
                {3, 5}, {localities[1], localities[0]}));
        assign_values(first, {0, 1, 2, 2, 9});
        assign_values(second, {0, 2, 3, 9});

        auto end = hpx::set_symmetric_difference(hpx::execution::par,
            std::next(first.begin()), std::prev(first.end()),
            std::next(second.begin()), std::prev(second.end()),
            std::next(output.begin(), 2));
        HPX_TEST(end == std::next(output.begin(), 5));
        HPX_TEST(collect_values(output) ==
            std::vector<int>({-1, -1, 1, 2, 3, -1, -1, -1}));

        assign_values(output, std::vector<int>(8, -1));
        auto empty_first_end = hpx::set_symmetric_difference(
            hpx::execution::seq, first.begin(), first.begin(), second.begin(),
            second.end(), std::next(output.begin()));
        HPX_TEST(empty_first_end == std::next(output.begin(), 5));
        HPX_TEST(collect_values(output) ==
            std::vector<int>({-1, 0, 2, 3, 9, -1, -1, -1}));
    }

    void run_large_equal_group(std::vector<hpx::id_type> const& localities)
    {
        constexpr std::size_t first_size = 16400;
        constexpr std::size_t second_size = 8200;
        hpx::partitioned_vector<int> first(first_size, 7,
            hpx::explicit_container_layout({8180, 8200, 20},
                {localities[0], localities[1], localities[0]}));
        hpx::partitioned_vector<int> second(second_size, 7,
            hpx::explicit_container_layout({4096, 4096, 8},
                {localities[1], localities[0], localities[1]}));
        hpx::partitioned_vector<int> output(first_size + second_size, -1,
            hpx::explicit_container_layout({1, 8190, 4100, 12309},
                {localities[1], localities[0], localities[1], localities[0]}));

        auto end =
            hpx::set_symmetric_difference(hpx::execution::par, first.begin(),
                first.end(), second.begin(), second.end(), output.begin());
        HPX_TEST(end ==
            std::next(
                output.begin(), static_cast<std::ptrdiff_t>(second_size)));

        auto values = collect_values(output);
        auto const middle =
            std::next(values.begin(), static_cast<std::ptrdiff_t>(second_size));
        HPX_TEST(std::all_of(
            values.begin(), middle, [](int value) { return value == 7; }));
        HPX_TEST(std::all_of(
            middle, values.end(), [](int value) { return value == -1; }));
    }
}    // namespace

int main()
{
    auto localities = hpx::find_all_localities();
    HPX_TEST(localities.size() >= 2);
    if (localities.size() < 2)
        return hpx::util::report_errors();

    std::vector<int> const first{1, 2, 2, 2, 4, 7, 8};
    std::vector<int> const second{2, 2, 3, 4, 9, 9};
    run_case(hpx::execution::seq, first, second, localities);
    run_case(hpx::execution::par, first, second, localities);
    run_case(
        hpx::execution::seq(hpx::execution::task), first, second, localities);
    run_case(
        hpx::execution::par(hpx::execution::task), first, second, localities);

    std::vector<int> many1(17000);
    std::vector<int> many2(17000);
    std::iota(many1.begin(), many1.end(), 0);
    std::iota(many2.begin(), many2.end(), 0);
    for (auto& value : many1)
        value *= 2;
    for (auto& value : many2)
        value = value * 2 + 1;
    run_case(hpx::execution::par, many1, many2, localities);
    run_ranges_case(localities);
    run_exception_case(localities);
    run_subrange_case(localities);
    run_large_equal_group(localities);
    return hpx::util::report_errors();
}
