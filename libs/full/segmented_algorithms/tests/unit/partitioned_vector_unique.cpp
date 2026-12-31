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
#include <vector>

namespace {
    struct same_decade
    {
        bool operator()(int lhs, int rhs) const
        {
            return lhs / 10 == rhs / 10;
        }
    };

    template <typename Run>
    void verify_range(Run run, std::vector<int> const& values,
        std::ptrdiff_t offset, std::ptrdiff_t length)
    {
        auto localities = hpx::find_all_localities();
        std::vector<int> input = values;
        auto begin = input.begin() + offset;
        auto end = begin + length;
        auto reference = std::unique(begin, end, same_decade{});
        auto source = selection_tests::make_source(values, localities);
        auto first = source.begin() + offset;
        auto last = first + length;
        auto result = run(first, last, same_decade{});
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
    selection_tests::exercise(hpx::unique,
        [](auto run, auto const& values, std::ptrdiff_t offset,
            std::ptrdiff_t length) {
            verify_range(run, values, offset, length);
        });
    auto source = selection_tests::make_source(
        {1, 1, 2, 2, 1, 1, 3, 3, 3, 1, 1, 1}, hpx::find_all_localities());
    auto last = hpx::unique(source.begin(), source.end());
    HPX_TEST(last == source.begin() + 5);
    std::vector<int> const expected{1, 2, 1, 3, 1};
    for (std::size_t i = 0; i != expected.size(); ++i)
        HPX_TEST_EQ(static_cast<int>(source[i]), expected[i]);
    return hpx::util::report_errors();
}
