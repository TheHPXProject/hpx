//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_reverse.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <vector>

struct const_sensitive_value
{
    int value = 0;
    bool assigned_from_const = false;

    const_sensitive_value() = default;
    const_sensitive_value(const_sensitive_value const&) = default;

    explicit const_sensitive_value(int value)
      : value(value)
    {
    }

    const_sensitive_value& operator=(const_sensitive_value const& other)
    {
        value = other.value;
        assigned_from_const = true;
        return *this;
    }

    const_sensitive_value& operator=(const_sensitive_value& other)
    {
        value = other.value;
        assigned_from_const = false;
        return *this;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value & assigned_from_const;
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(const_sensitive_value)

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

template <typename ExPolicy>
void test_reverse_copy(
    ExPolicy policy, std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> input(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> output(10, -1,
        hpx::explicit_container_layout(
            {5, 5}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = static_cast<int>(i + 1);
    }

    auto result = hpx::reverse_copy(
        policy, input.begin() + 1, input.end() - 1, output.begin() + 2);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(result.get() == output.begin() + 8);
    }
    else
    {
        HPX_TEST(result == output.begin() + 8);
    }

    for (std::size_t i = 0; i != output.size(); ++i)
    {
        int const expected = i >= 2 && i < 8 ? 9 - static_cast<int>(i) : -1;
        HPX_TEST_EQ(static_cast<int>(output[i]), expected);
    }
    for (std::size_t i = 0; i != input.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(input[i]), static_cast<int>(i + 1));
    }

    auto empty =
        hpx::reverse_copy(policy, input.begin(), input.begin(), output.begin());
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(empty.get() == output.begin());
    }
    else
    {
        HPX_TEST(empty == output.begin());
    }
}

void test_reverse_copy_without_policy(
    std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> input(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> output(8, -1,
        hpx::explicit_container_layout(
            {5, 3}, {localities.front(), localities.back()}));
    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = static_cast<int>(i + 1);
    }

    HPX_TEST(hpx::reverse_copy(input.begin(), input.end(), output.begin()) ==
        output.end());
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(output[i]), 8 - static_cast<int>(i));
    }

    // The source can begin or end exactly at a partition boundary.
    output[4] = -1;
    HPX_TEST(hpx::reverse_copy(input.begin() + 3, input.begin() + 4,
                 output.begin() + 4) == output.begin() + 5);
    HPX_TEST_EQ(static_cast<int>(output[4]), 4);
    output[5] = -1;
    HPX_TEST(hpx::reverse_copy(input.begin() + 2, input.begin() + 3,
                 output.begin() + 5) == output.begin() + 6);
    HPX_TEST_EQ(static_cast<int>(output[5]), 3);

    hpx::partitioned_vector<int> const& const_input = input;
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        output[i] = -1;
    }
    HPX_TEST(hpx::reverse_copy(const_input.begin(), const_input.end(),
                 output.begin()) == output.end());
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(output[i]), 8 - static_cast<int>(i));
    }
}

void test_const_assignment(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<const_sensitive_value> input(4,
        hpx::explicit_container_layout(
            {2, 2}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<const_sensitive_value> output(4,
        const_sensitive_value{},
        hpx::explicit_container_layout(
            {2, 2}, {localities.front(), localities.back()}));
    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = const_sensitive_value{static_cast<int>(i + 1)};
    }

    hpx::partitioned_vector<const_sensitive_value> const& source = input;
    HPX_TEST(hpx::reverse_copy(source.begin(), source.end(), output.begin()) ==
        output.end());
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        const_sensitive_value const value = output[i];
        HPX_TEST_EQ(value.value, 4 - static_cast<int>(i));
        HPX_TEST(value.assigned_from_const);
    }
}

int main()
{
    auto const localities = hpx::find_all_localities();
    test_reverse_copy_without_policy(localities);
    test_const_assignment(localities);
    test_reverse_copy(hpx::execution::seq, localities);
    test_reverse_copy(hpx::execution::par, localities);
    test_reverse_copy(hpx::execution::seq(hpx::execution::task), localities);
    test_reverse_copy(hpx::execution::par(hpx::execution::task), localities);
    return hpx::util::report_errors();
}
