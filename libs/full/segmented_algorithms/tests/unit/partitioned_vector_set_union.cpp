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
#include <atomic>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <vector>

struct lifecycle_parameters
{
    std::reference_wrapper<std::atomic<int>> begin;
    std::reference_wrapper<std::atomic<int>> scheduled;
    std::reference_wrapper<std::atomic<int>> end;

    template <typename Executor>
    void mark_begin_execution(Executor&&) const noexcept
    {
        ++begin.get();
    }

    template <typename Executor>
    void mark_end_of_scheduling(Executor&&) const noexcept
    {
        ++scheduled.get();
    }

    template <typename Executor>
    void mark_end_execution(Executor&&) const noexcept
    {
        ++end.get();
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<
    lifecycle_parameters> : std::true_type
{
};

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

    struct stateful_compare
    {
        int offset;

        bool operator()(int left, int right) const
        {
            return left + offset < right + offset;
        }
    };

    struct int_key
    {
        long operator()(int value) const
        {
            return value;
        }
    };

    struct double_key
    {
        double operator()(double value) const
        {
            return value;
        }
    };

    template <typename T>
    void assign_values(
        hpx::partitioned_vector<T>& destination, std::vector<T> const& values)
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
                partition, positions, std::vector<T>(first, last)));
            first = last;
        }
        for (auto& operation : operations)
            operation.get();
    }

    template <typename T>
    std::vector<T> collect_values(hpx::partitioned_vector<T> const& values)
    {
        std::vector<T> result;
        for (std::size_t partition = 0;
            partition != values.get_partition_sizes().size(); ++partition)
        {
            auto block = values.get_values(partition).get();
            result.insert(result.end(), block.begin(), block.end());
        }
        return result;
    }

    template <typename Policy, typename Comp = std::less<int>>
    void run_case(Policy policy, std::vector<int> const& first_values,
        std::vector<int> const& second_values,
        std::vector<hpx::id_type> const& localities, Comp comp = Comp())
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
        auto expected_end = std::set_union(first_values.begin(),
            first_values.end(), second_values.begin(), second_values.end(),
            expected.begin(), comp);
        std::size_t const count = static_cast<std::size_t>(
            std::distance(expected.begin(), expected_end));

        auto result = hpx::set_union(policy, first.begin(), first.end(),
            second.begin(), second.end(), output.begin(), comp);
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
        auto result = hpx::ranges::set_union(first.begin(), first.end(),
            second.begin(), second.end(), output.begin(), hpx::ranges::less{},
            project, project);
        HPX_TEST(result.in1 == first.end());
        HPX_TEST(result.in2 == second.end());
        HPX_TEST(result.out == std::next(output.begin(), 5));
        HPX_TEST(collect_values(output) ==
            std::vector<int>({10, 20, 20, 30, 40, -1, -1, -1}));

        assign_values(output, std::vector<int>(8, -1));
        auto end = hpx::set_union(first.begin(), first.end(), second.begin(),
            second.end(), output.begin());
        HPX_TEST(end == std::next(output.begin(), 6));
        HPX_TEST(collect_values(output) ==
            std::vector<int>({10, 11, 20, 20, 30, 40, -1, -1}));
    }

    void run_heterogeneous_case(std::vector<hpx::id_type> const& localities)
    {
        auto first_layout = hpx::explicit_container_layout(
            {2, 2}, {localities[0], localities[1]});
        auto second_layout = hpx::explicit_container_layout(
            {2, 2}, {localities[1], localities[0]});
        hpx::partitioned_vector<int> first(4, first_layout);
        hpx::partitioned_vector<double> second(4, second_layout);
        hpx::partitioned_vector<double> output(8, -1.0,
            hpx::explicit_container_layout(
                {3, 5}, {localities[1], localities[0]}));
        assign_values(first, {1, 3, 3, 7});
        assign_values(second, {2.0, 3.0, 4.0, 8.0});

        auto result = hpx::ranges::set_union(hpx::execution::par, first.begin(),
            first.end(), second.begin(), second.end(), output.begin(),
            hpx::ranges::less{}, int_key{}, double_key{});
        HPX_TEST(result.in1 == first.end());
        HPX_TEST(result.in2 == second.end());
        HPX_TEST(result.out == std::next(output.begin(), 7));
        HPX_TEST(collect_values(output) ==
            std::vector<double>({1, 2, 3, 3, 4, 7, 8, -1}));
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

        auto result = hpx::set_union(hpx::execution::par(hpx::execution::task),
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

        auto end = hpx::set_union(hpx::execution::par, std::next(first.begin()),
            std::prev(first.end()), std::next(second.begin()),
            std::prev(second.end()), std::next(output.begin(), 2));
        HPX_TEST(end == std::next(output.begin(), 6));
        HPX_TEST(collect_values(output) ==
            std::vector<int>({-1, -1, 1, 2, 2, 3, -1, -1}));
    }
}    // namespace

int main()
{
    auto localities = hpx::find_all_localities();
    HPX_TEST(!localities.empty());
    if (localities.empty())
        return hpx::util::report_errors();
    if (localities.size() == 1)
        localities.push_back(localities.front());

    std::vector<int> const first{1, 2, 2, 2, 4, 7, 8};
    std::vector<int> const second{2, 2, 3, 4, 9, 9};
    run_case(hpx::execution::seq, first, second, localities);
    run_case(hpx::execution::par, first, second, localities);
    run_case(hpx::execution::par.on(hpx::execution::parallel_executor{}), first,
        second, localities);
    run_case(
        hpx::execution::par, first, second, localities, stateful_compare{7});
    run_case(
        hpx::execution::seq(hpx::execution::task), first, second, localities);
    run_case(
        hpx::execution::par(hpx::execution::task), first, second, localities);
    run_case(
        hpx::execution::par, {10, 11, 12, 13, 14}, {0, 1, 2, 3, 4}, localities);
    run_case(
        hpx::execution::par, {0, 1, 2, 3, 4}, {10, 11, 12, 13, 14}, localities);

    std::vector<int> many1(17000);
    std::vector<int> many2(17000);
    std::iota(many1.begin(), many1.end(), 0);
    std::iota(many2.begin(), many2.end(), 0);
    run_case(hpx::execution::par, many1, many2, localities);
    std::vector<int> equal_values(150000, 7);
    run_case(hpx::execution::par, equal_values, equal_values, localities);
    std::vector<int> distributed1(150000);
    std::vector<int> distributed2(150000);
    std::iota(distributed1.begin(), distributed1.end(), 0);
    std::iota(distributed2.begin(), distributed2.end(), 75000);
    // More than 1 MiB of multi-key input exercises the count/write path.
    run_case(hpx::execution::par, distributed1, distributed2, localities);

    std::atomic<int> begun{0};
    std::atomic<int> scheduled{0};
    std::atomic<int> ended{0};
    auto const params = lifecycle_parameters{
        std::ref(begun), std::ref(scheduled), std::ref(ended)};
    run_case(hpx::execution::par.with(params), first, second, localities);
    HPX_TEST_EQ(begun.load(), 1);
    HPX_TEST_EQ(scheduled.load(), 1);
    HPX_TEST_EQ(ended.load(), 1);
    begun = 0;
    scheduled = 0;
    ended = 0;
    run_case(hpx::execution::par(hpx::execution::task).with(params), first,
        second, localities);
    HPX_TEST_EQ(begun.load(), 1);
    HPX_TEST_EQ(scheduled.load(), 1);
    HPX_TEST_EQ(ended.load(), 1);
    run_ranges_case(localities);
    run_heterogeneous_case(localities);
    run_exception_case(localities);
    run_subrange_case(localities);
    return hpx::util::report_errors();
}
