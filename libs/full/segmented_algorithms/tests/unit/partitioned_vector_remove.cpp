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
        auto reference = std::remove(begin, end, 2);
        auto source = selection_tests::make_source(values, localities);
        auto first = source.begin() + offset;
        auto last = first + length;
        auto result = run(first, last, 2);
        HPX_TEST(result == source.begin() + (reference - input.begin()));
        // The suffix of the compacted subrange is unspecified.
        for (auto i = input.begin(); i != reference; ++i)
            HPX_TEST_EQ(
                static_cast<int>(
                    source[static_cast<std::size_t>(i - input.begin())]),
                *i);
        for (auto i = end; i != input.end(); ++i)
            HPX_TEST_EQ(
                static_cast<int>(
                    source[static_cast<std::size_t>(i - input.begin())]),
                *i);
    }
}    // namespace

int main()
{
    selection_tests::exercise(hpx::remove,
        [](auto run, auto const& values, std::ptrdiff_t offset,
            std::ptrdiff_t length) {
            verify_range(run, values, offset, length);
        });
    for (bool use_policy : {false, true})
    {
        hpx::partitioned_vector<std::string> words(6, std::string("abc"),
            hpx::container_layout(3, hpx::find_all_localities()));
        words[3] = std::string("keep");
        auto end = use_policy ? hpx::remove(hpx::execution::par, words.begin(),
                                    words.end(), std::string("abc")) :
                                hpx::remove(words.begin(), words.end(), "abc");
        HPX_TEST(end == words.begin() + 1);
        HPX_TEST_EQ(static_cast<std::string>(words[0]), std::string("keep"));
    }
    hpx::partitioned_vector<int> values(
        4, 1, hpx::container_layout(2, hpx::find_all_localities()));
    values[1] = 2;
    values[3] = 3;
    auto end = hpx::remove(
        hpx::execution::par, values.begin(), values.end(), values[0]);
    HPX_TEST(end == values.begin() + 2);
    HPX_TEST_EQ(static_cast<int>(values[0]), 2);
    HPX_TEST_EQ(static_cast<int>(values[1]), 3);
    return hpx::util::report_errors();
}
