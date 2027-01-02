//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_reverse.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <utility>
#include <vector>

struct tracked_swap
{
    int value = 0;
    bool swapped = false;

    tracked_swap() = default;
    explicit tracked_swap(int value)
      : value(value)
    {
    }

    friend void swap(tracked_swap& left, tracked_swap& right) noexcept
    {
        using std::swap;
        swap(left.value, right.value);
        left.swapped = true;
        right.swapped = true;
    }

    template <typename Archive>
    void serialize(Archive& archive, unsigned)
    {
        archive & value & swapped;
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(tracked_swap)
HPX_REGISTER_PARTITIONED_VECTOR(bool)
#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

using vector_type = hpx::partitioned_vector<int>;

std::vector<int> read_values(vector_type const& values)
{
    std::vector<std::size_t> positions(values.size());
    std::iota(positions.begin(), positions.end(), std::size_t{0});
    return values.get_values(hpx::launch::sync, positions);
}

void set_values(vector_type& values, std::vector<int> const& input)
{
    std::vector<std::size_t> positions(input.size());
    std::iota(positions.begin(), positions.end(), std::size_t{0});
    values.set_values(hpx::launch::sync, positions, input);
}

template <typename Reverse>
void test_range(
    vector_type& values, std::size_t begin, std::size_t end, Reverse&& reverse)
{
    std::vector<int> input(values.size());
    std::iota(input.begin(), input.end(), 10);
    set_values(values, input);

    std::vector<int> expected = input;
    std::reverse(expected.begin() + begin, expected.begin() + end);
    reverse(values.begin() + begin, values.begin() + end);
    HPX_TEST(read_values(values) == expected);
}

template <typename Reverse>
void test_ranges(vector_type& values, Reverse&& reverse)
{
    test_range(values, 0, values.size(), reverse);
    test_range(values, 1, values.size() - 1, reverse);
    test_range(values, 2, 8, reverse);
    test_range(values, 0, 3, reverse);
    test_range(values, 4, 8, reverse);
    test_range(values, 4, 5, reverse);
    test_range(values, 4, 4, reverse);
}

int main()
{
    auto localities = hpx::find_all_localities();
    HPX_TEST(localities.size() >= 2);
    if (localities.size() < 2)
        return hpx::util::report_errors();

    std::vector<hpx::id_type> owners{
        localities[0], localities[1], localities[0], localities[1]};
    vector_type values(
        13, 0, hpx::explicit_container_layout({3, 1, 5, 4}, owners));

    vector_type empty;
    hpx::reverse(empty.begin(), empty.end());
    hpx::reverse(hpx::execution::seq, empty.begin(), empty.end());
    hpx::reverse(hpx::execution::par, empty.begin(), empty.end());
    hpx::reverse(
        hpx::execution::seq(hpx::execution::task), empty.begin(), empty.end())
        .get();
    hpx::reverse(
        hpx::execution::par(hpx::execution::task), empty.begin(), empty.end())
        .get();

    test_ranges(
        values, [](auto first, auto last) { hpx::reverse(first, last); });
    test_ranges(values, [](auto first, auto last) {
        hpx::reverse(hpx::execution::seq, first, last);
    });
    test_ranges(values, [](auto first, auto last) {
        hpx::reverse(hpx::execution::par, first, last);
    });
    test_ranges(values, [](auto first, auto last) {
        hpx::reverse(hpx::execution::seq(hpx::execution::task), first, last)
            .get();
    });
    test_ranges(values, [](auto first, auto last) {
        hpx::reverse(hpx::execution::par(hpx::execution::task), first, last)
            .get();
    });
    test_range(values, 0, values.size(), [](auto first, auto last) {
        hpx::reverse(hpx::execution::par(hpx::execution::task)
                         .on(hpx::execution::parallel_executor{}),
            first, last)
            .get();
    });
    test_range(values, 0, values.size(), [](auto first, auto last) {
        hpx::reverse(
            hpx::execution::par.on(hpx::execution::parallel_executor{}), first,
            last);
    });

    // Eight independent exchanges require two bounded parallel batches.
    std::vector<std::size_t> sizes(16, 1);
    std::vector<hpx::id_type> many_owners;
    for (std::size_t i = 0; i != sizes.size(); ++i)
        many_owners.push_back(localities[i % 2]);
    vector_type many_partitions(
        16, 0, hpx::explicit_container_layout(sizes, many_owners));
    test_range(many_partitions, 0, 16, [](auto first, auto last) {
        hpx::reverse(hpx::execution::par, first, last);
    });
    test_range(many_partitions, 1, 15, [](auto first, auto last) {
        hpx::reverse(hpx::execution::par(hpx::execution::task), first, last)
            .get();
    });

    // A remote exchange must invoke the value type's ADL swap for every
    // pair, including the middle element of a three-element chunk.
    hpx::partitioned_vector<tracked_swap> custom(6, tracked_swap{},
        hpx::explicit_container_layout(
            {3, 3}, std::vector<hpx::id_type>{localities[0], localities[1]}));
    std::vector<std::size_t> positions(6);
    std::iota(positions.begin(), positions.end(), std::size_t{0});
    std::vector<tracked_swap> input;
    for (int i = 0; i != 6; ++i)
        input.emplace_back(i);
    custom.set_values(hpx::launch::sync, positions, input);
    hpx::reverse(custom.begin(), custom.end());
    auto const output = custom.get_values(hpx::launch::sync, positions);
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        HPX_TEST_EQ(output[i].value, 5 - static_cast<int>(i));
        HPX_TEST(output[i].swapped);
    }

    hpx::partitioned_vector<bool> packed(6, false,
        hpx::explicit_container_layout(
            {4, 1, 1}, {localities[0], localities[1], localities[0]}));
    bool const packed_input[]{true, false, true, false, false, false};
    for (int run = 0; run != 8; ++run)
    {
        for (std::size_t i = 0; i != 6; ++i)
            packed[i] = packed_input[i];
        hpx::reverse(hpx::execution::par, packed.begin(), packed.end());
        for (std::size_t i = 0; i != 6; ++i)
            HPX_TEST_EQ(static_cast<bool>(packed[i]), packed_input[5 - i]);
    }

    return hpx::util::report_errors();
}
#endif
