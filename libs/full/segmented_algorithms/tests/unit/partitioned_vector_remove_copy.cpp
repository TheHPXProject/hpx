//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "partitioned_selection_tests.hpp"

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace {

    template <typename Run>
    void verify_range(Run run, std::vector<int> const& values,
        std::ptrdiff_t offset, std::ptrdiff_t length)
    {
        auto localities = hpx::find_all_localities();
        std::vector<int> input = values;
        auto begin = input.begin() + offset;
        auto end = begin + length;
        std::vector<int> expected(values.size() + 3, -99);
        auto reference = std::remove_copy(begin, end, expected.begin() + 1, 2);
        auto source = selection_tests::make_source(values, localities);
        auto first = source.cbegin() + offset;
        auto last = first + length;
        auto owners = localities;
        std::reverse(owners.begin(), owners.end());
        hpx::partitioned_vector<int> output(
            expected.size(), -99, hpx::container_layout(7, owners));
        auto dest = output.begin() + 1;
        auto result = run(first, last, dest, 2);
        HPX_TEST(result == output.begin() + (reference - expected.begin()));
        selection_tests::check_values(output, expected);
        selection_tests::check_values(source, values);
    }
}    // namespace

int main()
{
    selection_tests::exercise(hpx::remove_copy,
        [](auto run, auto const& values, std::ptrdiff_t offset,
            std::ptrdiff_t length) {
            verify_range(run, values, offset, length);
        });
    auto localities = hpx::find_all_localities();
    hpx::partitioned_vector<std::string> words(
        6, std::string("abc"), hpx::container_layout(3, localities));
    words[3] = std::string("keep");
    hpx::partitioned_vector<std::string> output(
        6, std::string("untouched"), hpx::container_layout(2, localities));
    auto end = hpx::remove_copy(hpx::execution::par(hpx::execution::task),
        words.cbegin(), words.cend(), output.begin(), "abc")
                   .get();
    HPX_TEST(end == output.begin() + 1);
    HPX_TEST_EQ(static_cast<std::string>(output[0]), std::string("keep"));
    HPX_TEST_EQ(static_cast<std::string>(output[1]), std::string("untouched"));
    end = hpx::remove_copy(
        words.cbegin(), words.cend(), output.begin(), std::string("abc"));
    HPX_TEST(end == output.begin() + 1);
    HPX_TEST_EQ(static_cast<std::string>(output[0]), std::string("keep"));
    return hpx::util::report_errors();
}
