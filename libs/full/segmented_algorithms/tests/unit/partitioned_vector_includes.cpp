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
#include <hpx/modules/executors.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

namespace {

    void assign(
        hpx::partitioned_vector<int>& range, std::vector<int> const& values)
    {
        for (std::size_t index = 0; index != values.size(); ++index)
            range[index] = values[index];
    }

    template <typename Policy>
    void test_policy(Policy policy, std::vector<hpx::id_type> const& localities)
    {
        hpx::partitioned_vector<int> first(6,
            hpx::explicit_container_layout(
                {2, 1, 3}, {localities[0], localities[1], localities[0]}));
        hpx::partitioned_vector<int> second(3,
            hpx::explicit_container_layout(
                {1, 1, 1}, {localities[1], localities[0], localities[1]}));
        assign(first, {1, 2, 2, 4, 6, 8});
        assign(second, {2, 2, 8});

        auto result = hpx::includes(
            policy, first.begin(), first.end(), second.begin(), second.end());
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            HPX_TEST(result.get());
        else
            HPX_TEST(result);

        assign(second, {2, 2, 2});
        auto missing_duplicate = hpx::includes(
            policy, first.begin(), first.end(), second.begin(), second.end());
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            HPX_TEST(!missing_duplicate.get());
        else
            HPX_TEST(!missing_duplicate);

        assign(second, {0, 2, 8});
        auto missing_value = hpx::includes(
            policy, first.begin(), first.end(), second.begin(), second.end());
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            HPX_TEST(!missing_value.get());
        else
            HPX_TEST(!missing_value);
    }

    void test_no_policy(std::vector<hpx::id_type> const& localities)
    {
        hpx::partitioned_vector<int> first(5,
            hpx::explicit_container_layout(
                {2, 3}, {localities[0], localities[1]}));
        hpx::partitioned_vector<int> second(3,
            hpx::explicit_container_layout(
                {1, 2}, {localities[1], localities[0]}));
        assign(first, {9, 7, 7, 4, 1});
        assign(second, {7, 7, 4});

        HPX_TEST(hpx::includes(first.begin(), first.end(), second.begin(),
            second.end(), std::greater<>{}));
        HPX_TEST(hpx::ranges::includes(first.begin(), first.end(),
            second.begin(), second.end(), std::greater<>{}));
        HPX_TEST(hpx::includes(first.begin(), first.end(), second.begin(),
            second.begin(), std::greater<>{}));
        HPX_TEST(!hpx::includes(first.begin(), first.begin(), second.begin(),
            second.end(), std::greater<>{}));

        assign(second, {7, 7, 7});
        HPX_TEST(!hpx::ranges::includes(first.begin(), first.end(),
            second.begin(), second.end(), std::greater<>{}));

        assign(first, {10, 20, 20, 30, 40});
        assign(second, {1, 2, 2});
        auto first_projection = [](int value) { return value / 10; };
        HPX_TEST(
            hpx::ranges::includes(first.begin(), first.end(), second.begin(),
                second.end(), hpx::ranges::less{}, first_projection));
        assign(second, {1, 2, 5});
        HPX_TEST(
            !hpx::ranges::includes(first.begin(), first.end(), second.begin(),
                second.end(), hpx::ranges::less{}, first_projection));

        assign(first, {1, 2, 3, 4, 5});
        assign(second, {100, 200, 300});
        auto second_projection = [](int value) { return value / 100; };
        HPX_TEST(hpx::ranges::includes(first.begin(), first.end(),
            second.begin(), second.end(), hpx::ranges::less{}, hpx::identity{},
            second_projection));

        assign(first, {1, 2, 2, 3, 4});
        assign(second, {2, 3, 4});
        HPX_TEST(hpx::includes(std::next(first.begin()), std::prev(first.end()),
            second.begin(), std::next(second.begin(), 2)));
        HPX_TEST(!hpx::includes(std::next(first.begin(), 2),
            std::prev(first.end()), second.begin(), second.end()));
    }

    struct throwing_compare
    {
        bool operator()(int, int) const
        {
            throw std::runtime_error("expected comparison error");
        }
    };

    void test_exception(std::vector<hpx::id_type> const& localities)
    {
        hpx::partitioned_vector<int> first(2,
            hpx::explicit_container_layout(
                {1, 1}, {localities[0], localities[1]}));
        hpx::partitioned_vector<int> second(
            1, hpx::explicit_container_layout({1}, {localities[1]}));
        assign(first, {1, 2});
        assign(second, {1});

        auto result = hpx::includes(hpx::execution::par(hpx::execution::task),
            first.begin(), first.end(), second.begin(), second.end(),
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
}    // namespace

int main()
{
    auto const localities = hpx::find_all_localities();
    HPX_TEST(localities.size() >= 2);
    if (localities.size() < 2)
        return hpx::util::report_errors();

    test_no_policy(localities);
    test_policy(hpx::execution::seq, localities);
    test_policy(hpx::execution::par, localities);
    test_policy(hpx::execution::seq(hpx::execution::task), localities);
    test_policy(hpx::execution::par(hpx::execution::task), localities);
    test_policy(hpx::execution::par(hpx::execution::task)
                    .on(hpx::execution::parallel_executor{}),
        localities);
    test_exception(localities);
    return hpx::util::report_errors();
}
