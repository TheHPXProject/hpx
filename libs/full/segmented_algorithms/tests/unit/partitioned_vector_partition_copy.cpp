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
    struct even
    {
        bool operator()(int x) const
        {
            return x % 2 == 0;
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
        std::vector<int> rejected(values.size() + 4, -98);
        auto reference = std::partition_copy(
            begin, end, expected.begin() + 1, rejected.begin() + 2, even{});
        auto source = selection_tests::make_source(values, localities);
        auto first = source.cbegin() + offset;
        auto last = first + length;
        auto owners = localities;
        std::reverse(owners.begin(), owners.end());
        hpx::partitioned_vector<int> output(
            expected.size(), -99, hpx::container_layout(7, owners));
        auto dest = output.begin() + 1;
        hpx::partitioned_vector<int> false_output(
            rejected.size(), -98, hpx::container_layout(5, localities));
        auto other = false_output.begin() + 2;
        auto result = run(first, last, dest, other, even{});
        HPX_TEST(result.first ==
            output.begin() + (reference.first - expected.begin()));
        selection_tests::check_values(output, expected);
        HPX_TEST(result.second ==
            false_output.begin() + (reference.second - rejected.begin()));
        selection_tests::check_values(false_output, rejected);
        selection_tests::check_values(source, values);
    }
}    // namespace

int main()
{
    selection_tests::exercise(hpx::partition_copy,
        [](auto run, auto const& values, std::ptrdiff_t offset,
            std::ptrdiff_t length) {
            verify_range(run, values, offset, length);
        });
    return hpx::util::report_errors();
}
