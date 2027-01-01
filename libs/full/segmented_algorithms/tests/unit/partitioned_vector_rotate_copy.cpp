//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_rotate.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

template <typename ExPolicy>
void test_rotate_copy(
    ExPolicy policy, std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> input(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> output(9, -1,
        hpx::explicit_container_layout(
            {5, 4}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = static_cast<int>(i + 1);
    }

    auto result = hpx::rotate_copy(policy, input.begin() + 1, input.begin() + 4,
        input.begin() + 7, output.begin() + 1);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(result.get() == output.begin() + 7);
    }
    else
    {
        HPX_TEST(result == output.begin() + 7);
    }

    int const expected[] = {-1, 5, 6, 7, 2, 3, 4, -1, -1};
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(output[i]), expected[i]);
    }
    for (std::size_t i = 0; i != input.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(input[i]), static_cast<int>(i + 1));
    }

    auto empty = hpx::rotate_copy(policy, input.begin() + 4, input.begin() + 4,
        input.begin() + 4, output.begin() + 4);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(empty.get() == output.begin() + 4);
    }
    else
    {
        HPX_TEST(empty == output.begin() + 4);
    }
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(output[i]), expected[i]);
    }
}

void test_rotate_copy_without_policy(
    std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> input(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> output(9, -1,
        hpx::explicit_container_layout(
            {5, 4}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = static_cast<int>(i + 1);
    }

    auto check = [&](std::size_t first, std::size_t middle, std::size_t last,
                     std::vector<int> const& expected) {
        for (std::size_t i = 0; i != output.size(); ++i)
        {
            output[i] = -1;
        }

        auto result = hpx::rotate_copy(input.begin() + first,
            input.begin() + middle, input.begin() + last, output.begin() + 1);
        HPX_TEST(result == output.begin() + 1 + (last - first));

        for (std::size_t i = 0; i != output.size(); ++i)
        {
            HPX_TEST_EQ(static_cast<int>(output[i]), expected[i]);
        }
    };

    check(1, 4, 7, {-1, 5, 6, 7, 2, 3, 4, -1, -1});
    check(1, 1, 7, {-1, 2, 3, 4, 5, 6, 7, -1, -1});
    check(1, 7, 7, {-1, 2, 3, 4, 5, 6, 7, -1, -1});
    check(4, 4, 4, {-1, -1, -1, -1, -1, -1, -1, -1, -1});
}

int main()
{
    auto const localities = hpx::find_all_localities();
    test_rotate_copy_without_policy(localities);
    test_rotate_copy(hpx::execution::seq, localities);
    test_rotate_copy(hpx::execution::par, localities);
    test_rotate_copy(hpx::execution::seq(hpx::execution::task), localities);
    test_rotate_copy(hpx::execution::par(hpx::execution::task), localities);

    return hpx::util::report_errors();
}
