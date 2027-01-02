//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

void check_result(hpx::partitioned_vector<int>& values, std::ptrdiff_t n,
    hpx::partitioned_vector<int>::iterator result)
{
    std::size_t const result_offset =
        n <= 0 ? 1 : (n >= 8 ? 9 : 1 + static_cast<std::size_t>(n));
    HPX_TEST(result == values.begin() + result_offset);

    if (n <= 0 || n >= 8)
    {
        for (std::size_t i = 0; i != values.size(); ++i)
        {
            HPX_TEST_EQ(static_cast<int>(values[i]), static_cast<int>(i + 1));
        }
    }
    else
    {
        HPX_TEST_EQ(static_cast<int>(values[0]), 1);
        HPX_TEST_EQ(static_cast<int>(values[9]), 10);
        for (std::size_t i = 1 + static_cast<std::size_t>(n); i != 9; ++i)
        {
            HPX_TEST_EQ(static_cast<int>(values[i]),
                static_cast<int>(i + 1 - static_cast<std::size_t>(n)));
        }
    }
}

template <typename ExPolicy>
void test_shift_right(ExPolicy policy, std::ptrdiff_t n,
    std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> values(10,
        hpx::explicit_container_layout({3, 4, 3},
            {localities.front(), localities.back(), localities.front()}));
    for (std::size_t i = 0; i != values.size(); ++i)
    {
        values[i] = static_cast<int>(i + 1);
    }

    auto operation =
        hpx::shift_right(policy, values.begin() + 1, values.begin() + 9, n);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        check_result(values, n, operation.get());
    }
    else
    {
        check_result(values, n, operation);
    }
}

template <typename Size>
void test_shift_right_without_policy(
    Size n, std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> values(10,
        hpx::explicit_container_layout({3, 4, 3},
            {localities.front(), localities.back(), localities.front()}));
    for (std::size_t i = 0; i != values.size(); ++i)
    {
        values[i] = static_cast<int>(i + 1);
    }

    auto result = hpx::shift_right(values.begin() + 1, values.begin() + 9, n);
    check_result(values, static_cast<std::ptrdiff_t>(n), result);
}

void test_empty_range(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> values(10,
        hpx::explicit_container_layout({3, 4, 3},
            {localities.front(), localities.back(), localities.front()}));
    for (std::size_t i = 0; i != values.size(); ++i)
    {
        values[i] = static_cast<int>(i + 1);
    }

    auto const position = values.begin() + 4;
    HPX_TEST(hpx::shift_right(position, position, 1) == position);
    auto operation = hpx::shift_right(
        hpx::execution::par(hpx::execution::task), position, position, 1);
    HPX_TEST(operation.get() == position);
    for (std::size_t i = 0; i != values.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(values[i]), static_cast<int>(i + 1));
    }
}

int main()
{
    auto const localities = hpx::find_all_localities();
    test_empty_range(localities);
    // HPX treats a negative count as a no-op.
    for (std::ptrdiff_t n : {-2, 0, 1, 2, 3, 4, 7, 8, 9})
    {
        test_shift_right_without_policy(n, localities);
        test_shift_right(hpx::execution::seq, n, localities);
        test_shift_right(hpx::execution::par, n, localities);
        test_shift_right(
            hpx::execution::seq(hpx::execution::task), n, localities);
        test_shift_right(
            hpx::execution::par(hpx::execution::task), n, localities);
    }
    test_shift_right_without_policy(false, localities);
    test_shift_right_without_policy(true, localities);
    test_shift_right_without_policy(char{2}, localities);

    return hpx::util::report_errors();
}
