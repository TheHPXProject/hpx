//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_copy.hpp>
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
void test_copy_n(ExPolicy policy, std::vector<hpx::id_type> const& localities)
{
    std::vector<hpx::id_type> const input_owners{
        localities.front(), localities.back()};
    std::vector<hpx::id_type> const output_owners{
        localities.back(), localities.front()};

    hpx::partitioned_vector<int> input(
        8, hpx::explicit_container_layout({3, 5}, input_owners));
    hpx::partitioned_vector<int> output(
        10, -1, hpx::explicit_container_layout({5, 5}, output_owners));

    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = static_cast<int>(i + 1);
    }

    auto result = hpx::copy_n(policy, input.begin() + 1, 5, output.begin() + 2);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(result.get() == output.begin() + 7);
    }
    else
    {
        HPX_TEST(result == output.begin() + 7);
    }

    for (std::size_t i = 0; i != output.size(); ++i)
    {
        int const expected = i >= 2 && i < 7 ? static_cast<int>(i) : -1;
        HPX_TEST_EQ(static_cast<int>(output[i]), expected);
    }
    for (std::size_t i = 0; i != input.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(input[i]), static_cast<int>(i + 1));
    }

    auto empty = hpx::copy_n(policy, input.begin(), 0, output.begin());
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(empty.get() == output.begin());
    }
    else
    {
        HPX_TEST(empty == output.begin());
    }

    auto negative = hpx::copy_n(policy, input.begin(), -1, output.begin());
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(negative.get() == output.begin());
    }
    else
    {
        HPX_TEST(negative == output.begin());
    }
}

void test_copy_n_without_policy(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> input(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> output(8, -1,
        hpx::explicit_container_layout(
            {5, 3}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = static_cast<int>(i + 1);
    }

    HPX_TEST(hpx::copy_n(input.begin() + 1, 5, output.begin() + 2) ==
        output.begin() + 7);
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        int const expected = i >= 2 && i < 7 ? static_cast<int>(i) : -1;
        HPX_TEST_EQ(static_cast<int>(output[i]), expected);
    }
    HPX_TEST(hpx::copy_n(input.begin(), 0, output.begin()) == output.begin());
    HPX_TEST(hpx::copy_n(input.begin(), -1, output.begin()) == output.begin());
}

int main()
{
    auto const localities = hpx::find_all_localities();
    test_copy_n_without_policy(localities);
    test_copy_n(hpx::execution::seq, localities);
    test_copy_n(hpx::execution::par, localities);
    test_copy_n(hpx::execution::seq(hpx::execution::task), localities);
    test_copy_n(hpx::execution::par(hpx::execution::task), localities);

    return hpx::util::report_errors();
}
