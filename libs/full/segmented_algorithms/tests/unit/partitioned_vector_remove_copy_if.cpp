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
#include <memory>
#include <vector>

namespace {
    struct divisible_by
    {
        explicit divisible_by(int divisor)
          : divisor(divisor)
        {
        }
        bool operator()(int x) const
        {
            return x % divisor == 0;
        }
        template <typename Archive>
        void serialize(Archive&, unsigned)
        {
        }
        int divisor;
    };
    template <typename Archive>
    void save_construct_data(Archive& ar, divisible_by const* pred, unsigned)
    {
        ar << pred->divisor;
    }
    template <typename Archive>
    void load_construct_data(Archive& ar, divisible_by* pred, unsigned)
    {
        int divisor;
        ar >> divisor;
        std::construct_at(pred, divisor);
    }

    template <typename Run>
    void verify_range(Run run, std::vector<int> const& values,
        std::ptrdiff_t offset, std::ptrdiff_t length)
    {
        auto localities = hpx::find_all_localities();
        std::vector<int> input = values;
        auto begin = input.begin() + offset;
        auto end = begin + length;
        std::vector<int> expected(values.size() + 3, -99);
        auto reference = std::remove_copy_if(
            begin, end, expected.begin() + 1, divisible_by{2});
        auto source = selection_tests::make_source(values, localities);
        auto first = source.cbegin() + offset;
        auto last = first + length;
        auto owners = localities;
        std::reverse(owners.begin(), owners.end());
        hpx::partitioned_vector<int> output(
            expected.size(), -99, hpx::container_layout(7, owners));
        auto dest = output.begin() + 1;
        auto result = run(first, last, dest, divisible_by{2});
        HPX_TEST(result == output.begin() + (reference - expected.begin()));
        selection_tests::check_values(output, expected);
        selection_tests::check_values(source, values);
    }
}    // namespace

int main()
{
    selection_tests::exercise(hpx::remove_copy_if,
        [](auto run, auto const& values, std::ptrdiff_t offset,
            std::ptrdiff_t length) {
            verify_range(run, values, offset, length);
        });
    auto const owners = hpx::find_all_localities();
    hpx::partitioned_vector<int> input(4, 3, hpx::container_layout(2, owners));
    input[2] = 2;
    hpx::partitioned_vector<int> out(4, -1, hpx::container_layout(2, owners));
    auto end = hpx::copy_if(hpx::execution::par, input.cbegin(), input.cend(),
        out.begin(), divisible_by{3});
    HPX_TEST(end == out.begin() + 3);
    selection_tests::check_values(out, {3, 3, 3, -1});
    return hpx::util::report_errors();
}
