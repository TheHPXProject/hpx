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
        auto reference = std::stable_partition(begin, end, even{});
        auto source = selection_tests::make_source(values, localities);
        auto first = source.begin() + offset;
        auto last = first + length;
        auto result = run(first, last, even{});
        HPX_TEST(result == source.begin() + (reference - input.begin()));
        for (std::size_t i = 0; i != values.size(); ++i)
            HPX_TEST_EQ(static_cast<int>(source[i]), input[i]);
    }
}    // namespace

int main()
{
    selection_tests::exercise(hpx::stable_partition,
        [](auto run, auto const& values, std::ptrdiff_t offset,
            std::ptrdiff_t length) {
            verify_range(run, values, offset, length);
        });
    return hpx::util::report_errors();
}
