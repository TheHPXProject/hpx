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
#include <string>
#include <vector>

namespace {
    struct number_to_remove
    {
        explicit number_to_remove(int n)
          : value(n)
        {
        }
        int value;

        friend bool operator==(int, number_to_remove&) = delete;
        friend bool operator==(int x, number_to_remove const& number)
        {
            return x == number.value;
        }

        template <typename Archive>
        void serialize(Archive&, unsigned)
        {
        }
    };

    template <typename Archive>
    void save_construct_data(Archive& ar, number_to_remove const* p, unsigned)
    {
        ar << p->value;
    }

    template <typename Archive>
    void load_construct_data(Archive& ar, number_to_remove* p, unsigned)
    {
        int value;
        ar >> value;
        std::construct_at(p, value);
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
    output[0] = std::string("untouched");
    end = hpx::remove_copy(hpx::execution::par(hpx::execution::task),
        words.cbegin(), words.cend(), output.begin(), words[0])
              .get();
    HPX_TEST(end == output.begin() + 1);
    HPX_TEST_EQ(static_cast<std::string>(output[0]), std::string("keep"));
    HPX_TEST_EQ(static_cast<std::string>(output[1]), std::string("untouched"));
    hpx::partitioned_vector<int> numbers(
        4, 1, hpx::container_layout(2, localities));
    numbers[1] = 2;
    numbers[3] = 3;
    hpx::partitioned_vector<int> kept(
        4, -1, hpx::container_layout(2, localities));
    auto kept_end = hpx::remove_copy(hpx::execution::par, numbers.cbegin(),
        numbers.cend(), kept.begin(), number_to_remove{1});
    HPX_TEST(kept_end == kept.begin() + 2);
    selection_tests::check_values(kept, {2, 3, -1, -1});
    return hpx::util::report_errors();
}
