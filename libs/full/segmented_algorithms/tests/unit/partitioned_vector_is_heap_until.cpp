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

#include <cstddef>
#include <functional>
#include <new>
#include <stdexcept>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

namespace {

    using vector_type = hpx::partitioned_vector<int>;

    void assign(vector_type& values, std::vector<int> const& input)
    {
        for (std::size_t i = 0; i != input.size(); ++i)
            values[i] = input[i];
    }

    template <typename Policy>
    void test_policy(Policy policy, vector_type& values)
    {
        auto const first = values.begin();
        auto const last = values.end();
        auto result = hpx::is_heap_until(policy, first, last);
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            HPX_TEST(result.get() == first + 2);
        else
            HPX_TEST(result == first + 2);
    }

    void test_boundaries(std::vector<hpx::id_type> const& localities)
    {
        vector_type values(10,
            hpx::explicit_container_layout(
                {2, 3, 5}, {localities[0], localities[1], localities[0]}));
        assign(values, {10, 9, 11, 7, 6, 5, 4, 3, 2, 1});

        HPX_TEST(hpx::is_heap_until(values.begin(), values.end()) ==
            values.begin() + 2);
        test_policy(hpx::execution::seq, values);
        test_policy(hpx::execution::par, values);
        test_policy(hpx::execution::seq(hpx::execution::task), values);
        test_policy(hpx::execution::par(hpx::execution::task), values);

        assign(values, {10, 9, 8, 7, 6, 5, 4, 3, 2, 1});
        HPX_TEST(
            hpx::is_heap_until(values.begin(), values.end()) == values.end());
        HPX_TEST(hpx::ranges::is_heap_until(values.begin(), values.end()) ==
            values.end());
        HPX_TEST(hpx::ranges::is_heap_until(values.begin(), values.end(),
                     std::less<>{},
                     [](int value) { return value / 10; }) == values.end());
        HPX_TEST(hpx::is_heap_until(values.begin(), values.begin()) ==
            values.begin());
        HPX_TEST(hpx::is_heap_until(values.begin(), values.begin() + 1) ==
            values.begin() + 1);

        assign(values, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10});
        HPX_TEST(hpx::is_heap_until(values.begin(), values.end(),
                     std::greater<>{}) == values.end());

        assign(values, {99, 88, 10, 9, 11, 7, 6, 5, 4, 77});
        HPX_TEST(hpx::is_heap_until(values.begin() + 2, values.end() - 1) ==
            values.begin() + 4);
    }

    void test_multiple_blocks(std::vector<hpx::id_type> const& localities)
    {
        constexpr std::size_t count = 35000;
        vector_type values(count, 5,
            hpx::explicit_container_layout({10000, 10000, 15000},
                {localities[0], localities[1], localities[0]}));
        values[17000] = 6;
        values[18000] = 7;
        values[27000] = 8;

        HPX_TEST(hpx::is_heap_until(hpx::execution::par, values.begin(),
                     values.end()) == values.begin() + 17000);

        values[1] = 1;
        values[16385] = 2;
        auto throwing_less = [](int, int child) -> bool {
            if (child == 1)
                throw std::runtime_error("first heap block failed");
            if (child == 2)
                throw std::bad_alloc{};
            return false;
        };
        HPX_TEST_THROW(hpx::is_heap_until(hpx::execution::par, values.begin(),
                           values.end(), throwing_less),
            std::bad_alloc);

        values[1] = 5;
        HPX_TEST_THROW(hpx::is_heap_until(hpx::execution::par, values.begin(),
                           values.end(), throwing_less),
            std::bad_alloc);
    }

    void test_exception(std::vector<hpx::id_type> const& localities)
    {
        vector_type values(4, 13,
            hpx::explicit_container_layout(
                {2, 2}, {localities[0], localities[1]}));
        auto throwing_less = [](int, int) -> bool {
            throw std::runtime_error("heap comparison failed");
        };

        HPX_TEST_THROW(hpx::is_heap_until(hpx::execution::seq, values.begin(),
                           values.end(), throwing_less),
            hpx::exception_list);
        HPX_TEST_THROW(hpx::is_heap_until(hpx::execution::par, values.begin(),
                           values.end(), throwing_less),
            hpx::exception_list);

        auto result =
            hpx::is_heap_until(hpx::execution::par(hpx::execution::task),
                values.begin(), values.end(), throwing_less);
        HPX_TEST_THROW(result.get(), hpx::exception_list);
    }
}    // namespace

int main()
{
    auto const localities = hpx::find_all_localities();
    HPX_TEST(localities.size() >= 2);
    if (localities.size() < 2)
        return hpx::util::report_errors();

    test_boundaries(localities);
    test_multiple_blocks(localities);
    test_exception(localities);
    return hpx::util::report_errors();
}
