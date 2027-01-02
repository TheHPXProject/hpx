//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_swap_ranges.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

struct swap_record
{
    int value = 0;
    int swaps = 0;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value & swaps;
    }

    friend void swap(swap_record& left, swap_record& right) noexcept
    {
        using std::swap;
        swap(left.value, right.value);
        ++left.swaps;
        ++right.swaps;
    }
};

struct no_swap_record
{
    int value = 0;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value;
    }

    friend void swap(no_swap_record&, no_swap_record&) = delete;
};

struct throwing_swap_record
{
    int value = 0;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value;
    }

    friend void swap(throwing_swap_record&, throwing_swap_record&)
    {
        throw std::runtime_error("swap failed");
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(swap_record)
HPX_REGISTER_PARTITIONED_VECTOR(no_swap_record)
HPX_REGISTER_PARTITIONED_VECTOR(throwing_swap_record)
HPX_REGISTER_PARTITIONED_VECTOR(bool)

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

template <typename ExPolicy>
void test_policy(ExPolicy policy, std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> left(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> right(8,
        hpx::explicit_container_layout(
            {5, 3}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != 8; ++i)
    {
        left[i] = static_cast<int>(i + 1);
        right[i] = static_cast<int>(100 + i);
    }

    auto result = hpx::swap_ranges(
        policy, left.begin() + 1, left.begin() + 7, right.begin() + 2);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(result.get() == right.end());
    }
    else
    {
        HPX_TEST(result == right.end());
    }
    for (std::size_t i = 0; i != 8; ++i)
    {
        int const expected_left = i >= 1 && i < 7 ? static_cast<int>(101 + i) :
                                                    static_cast<int>(i + 1);
        int const expected_right =
            i >= 2 ? static_cast<int>(i) : static_cast<int>(100 + i);
        HPX_TEST_EQ(static_cast<int>(left[i]), expected_left);
        HPX_TEST_EQ(static_cast<int>(right[i]), expected_right);
    }

    auto empty =
        hpx::swap_ranges(policy, left.begin(), left.begin(), right.begin());
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(empty.get() == right.begin());
    }
    else
    {
        HPX_TEST(empty == right.begin());
    }
}

void test_without_policy(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> left(4,
        hpx::explicit_container_layout(
            {2, 2}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> right(4,
        hpx::explicit_container_layout(
            {1, 3}, {localities.back(), localities.front()}));
    for (std::size_t i = 0; i != 4; ++i)
    {
        left[i] = static_cast<int>(i);
        right[i] = static_cast<int>(10 + i);
    }
    HPX_TEST(hpx::swap_ranges(left.begin(), left.end(), right.begin()) ==
        right.end());
    for (std::size_t i = 0; i != 4; ++i)
    {
        HPX_TEST_EQ(static_cast<int>(left[i]), static_cast<int>(10 + i));
        HPX_TEST_EQ(static_cast<int>(right[i]), static_cast<int>(i));
    }
}

void test_ranges(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> left(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> right(6,
        hpx::explicit_container_layout(
            {4, 2}, {localities.back(), localities.front()}));
    for (std::size_t i = 0; i != 8; ++i)
    {
        left[i] = static_cast<int>(i + 1);
    }
    for (std::size_t i = 0; i != 6; ++i)
    {
        right[i] = static_cast<int>(100 + i);
    }

    auto result = hpx::ranges::swap_ranges(hpx::execution::par,
        left.begin() + 1, left.end(), right.begin() + 2, right.end());
    HPX_TEST(result.in1 == left.begin() + 5);
    HPX_TEST(result.in2 == right.end());
    for (std::size_t i = 0; i != 8; ++i)
    {
        int const expected = i >= 1 && i < 5 ? static_cast<int>(101 + i) :
                                               static_cast<int>(i + 1);
        HPX_TEST_EQ(static_cast<int>(left[i]), expected);
    }
    for (std::size_t i = 0; i != 6; ++i)
    {
        int const expected =
            i >= 2 ? static_cast<int>(i) : static_cast<int>(100 + i);
        HPX_TEST_EQ(static_cast<int>(right[i]), expected);
    }

    auto shorter = hpx::ranges::swap_ranges(
        left.begin() + 5, left.end(), right.begin(), right.begin() + 2);
    HPX_TEST(shorter.in1 == left.begin() + 7);
    HPX_TEST(shorter.in2 == right.begin() + 2);
    HPX_TEST_EQ(static_cast<int>(left[5]), 100);
    HPX_TEST_EQ(static_cast<int>(left[6]), 101);
    HPX_TEST_EQ(static_cast<int>(right[0]), 6);
    HPX_TEST_EQ(static_cast<int>(right[1]), 7);
}

void test_custom_swap(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<swap_record> left(
        1, hpx::explicit_container_layout({1}, {localities.front()}));
    hpx::partitioned_vector<swap_record> right(
        1, hpx::explicit_container_layout({1}, {localities.back()}));
    left[0] = swap_record{1, 0};
    right[0] = swap_record{2, 0};

    HPX_TEST(hpx::swap_ranges(left.begin(), left.end(), right.begin()) ==
        right.end());
    swap_record const left_result = left[0];
    swap_record const right_result = right[0];
    HPX_TEST_EQ(left_result.value, 2);
    HPX_TEST_EQ(right_result.value, 1);
    HPX_TEST_EQ(left_result.swaps, 1);
    HPX_TEST_EQ(right_result.swaps, 1);
}

void test_deleted_swap(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<no_swap_record> left(
        1, hpx::explicit_container_layout({1}, {localities.front()}));
    hpx::partitioned_vector<no_swap_record> right(
        1, hpx::explicit_container_layout({1}, {localities.back()}));
    left[0] = no_swap_record{1};
    right[0] = no_swap_record{2};

    HPX_TEST(hpx::swap_ranges(left.begin(), left.end(), right.begin()) ==
        right.end());
    no_swap_record const left_result = left[0];
    no_swap_record const right_result = right[0];
    HPX_TEST_EQ(left_result.value, 2);
    HPX_TEST_EQ(right_result.value, 1);
}

void test_throwing_swap(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<throwing_swap_record> left(
        1, hpx::explicit_container_layout({1}, {localities.front()}));
    hpx::partitioned_vector<throwing_swap_record> right(
        1, hpx::explicit_container_layout({1}, {localities.back()}));
    left[0] = throwing_swap_record{1};
    right[0] = throwing_swap_record{2};

    HPX_TEST_THROW(hpx::swap_ranges(left.begin(), left.end(), right.begin()),
        hpx::exception_list);
    HPX_TEST_THROW(hpx::swap_ranges(hpx::execution::seq, left.begin(),
                       left.end(), right.begin()),
        hpx::exception_list);
}

void test_packed_bool_chunks(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<bool> left(
        128, hpx::explicit_container_layout({128}, {localities.front()}));
    hpx::partitioned_vector<bool> right(128,
        hpx::explicit_container_layout(
            {3, 125}, {localities.back(), localities.front()}));
    for (std::size_t i = 0; i != 128; ++i)
    {
        left[i] = i % 2 == 0;
        right[i] = i % 3 == 0;
    }

    HPX_TEST(hpx::swap_ranges(hpx::execution::par, left.begin(), left.end(),
                 right.begin()) == right.end());
    for (std::size_t i = 0; i != 128; ++i)
    {
        HPX_TEST_EQ(static_cast<bool>(left[i]), i % 3 == 0);
        HPX_TEST_EQ(static_cast<bool>(right[i]), i % 2 == 0);
    }
}

int main()
{
    auto const localities = hpx::find_all_localities();
    test_without_policy(localities);
    test_policy(hpx::execution::seq, localities);
    test_policy(hpx::execution::par, localities);
    test_policy(hpx::execution::seq(hpx::execution::task), localities);
    test_policy(hpx::execution::par(hpx::execution::task), localities);
    test_ranges(localities);
    test_custom_swap(localities);
    test_deleted_swap(localities);
    test_throwing_swap(localities);
    test_packed_bool_chunks(localities);

    return hpx::util::report_errors();
}
