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
        std::vector<int> expected(values.size() + 3, -99);
        auto reference =
            std::unique_copy(begin, end, expected.begin() + 1, same_decade{});
        auto source = selection_tests::make_source(values, localities);
        auto first = source.cbegin() + offset;
        auto last = first + length;
        auto owners = localities;
        std::reverse(owners.begin(), owners.end());
        hpx::partitioned_vector<int> output(
            expected.size(), -99, hpx::container_layout(7, owners));
        auto dest = output.begin() + 1;
        auto result = run(first, last, dest, same_decade{});
        HPX_TEST(result == output.begin() + (reference - expected.begin()));
        selection_tests::check_values(output, expected);
        selection_tests::check_values(source, values);
    }
}    // namespace

int main()
{
    selection_tests::exercise(hpx::unique_copy,
        [](auto run, auto const& values, std::ptrdiff_t offset,
            std::ptrdiff_t length) {
            verify_range(run, values, offset, length);
        });
    auto source = selection_tests::make_source(
        {1, 1, 2, 2, 1, 1, 3, 3, 3, 1, 1, 1}, hpx::find_all_localities());
    hpx::partitioned_vector<int> output(
        12, -1, hpx::container_layout(3, hpx::find_all_localities()));
    auto last = hpx::unique_copy(source.begin(), source.end(), output.begin());
    HPX_TEST(last == output.begin() + 5);
    std::vector<int> const expected{1, 2, 1, 3, 1};
    for (std::size_t i = 0; i != expected.size(); ++i)
        HPX_TEST_EQ(static_cast<int>(output[i]), expected[i]);
    return hpx::util::report_errors();
}
