//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_rotate.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <numeric>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

using vector_type = hpx::partitioned_vector<int>;

void set_values(vector_type& values, std::vector<int> const& input)
{
    std::vector<std::size_t> positions(input.size());
    std::iota(positions.begin(), positions.end(), std::size_t{0});
    values.set_values(hpx::launch::sync, positions, input);
}

std::vector<int> read_values(vector_type const& values)
{
    std::vector<std::size_t> positions(values.size());
    std::iota(positions.begin(), positions.end(), std::size_t{0});
    return values.get_values(hpx::launch::sync, positions);
}

template <typename Rotate>
void test_case(vector_type& values, std::size_t begin, std::size_t middle,
    std::size_t end, Rotate&& rotate)
{
    std::vector<int> input(values.size());
    std::iota(input.begin(), input.end(), 10);
    set_values(values, input);

    std::vector<int> expected = input;
    auto const expected_result = std::rotate(expected.begin() + begin,
        expected.begin() + middle, expected.begin() + end);
    auto result = rotate(
        values.begin() + begin, values.begin() + middle, values.begin() + end);

    HPX_TEST(result ==
        values.begin() + std::distance(expected.begin(), expected_result));
    HPX_TEST(read_values(values) == expected);
}

template <typename Rotate>
void test_cases(vector_type& values, Rotate&& rotate)
{
    test_case(values, 0, 4, values.size(), rotate);
    test_case(values, 1, 3, values.size() - 1, rotate);
    test_case(values, 0, 0, values.size(), rotate);
    test_case(values, 0, values.size(), values.size(), rotate);
    test_case(values, 3, 4, 8, rotate);
    test_case(values, 5, 7, 7, rotate);
    test_case(values, 5, 5, 5, rotate);
}

int main()
{
    auto const localities = hpx::find_all_localities();
    HPX_TEST(localities.size() >= 2);
    if (localities.size() < 2)
        return hpx::util::report_errors();

    vector_type values(11, 0,
        hpx::explicit_container_layout({3, 1, 4, 3},
            std::vector<hpx::id_type>{
                localities[0], localities[1], localities[0], localities[1]}));

    test_cases(values, [](auto first, auto middle, auto last) {
        return hpx::rotate(first, middle, last);
    });
    test_cases(values, [](auto first, auto middle, auto last) {
        return hpx::rotate(hpx::execution::seq, first, middle, last);
    });
    test_cases(values, [](auto first, auto middle, auto last) {
        return hpx::rotate(hpx::execution::par, first, middle, last);
    });
    test_cases(values, [](auto first, auto middle, auto last) {
        return hpx::rotate(
            hpx::execution::seq(hpx::execution::task), first, middle, last)
            .get();
    });
    test_cases(values, [](auto first, auto middle, auto last) {
        return hpx::rotate(
            hpx::execution::par(hpx::execution::task), first, middle, last)
            .get();
    });

    return hpx::util::report_errors();
}
#endif
