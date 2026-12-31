//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The percentiles of percentile_histogram, against those of the sorted values

#include <hpx/config.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/statistics.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

void test_values(std::vector<std::int64_t> values)
{
    hpx::util::percentile_histogram h;
    for (std::int64_t const v : values)
        h.add(v);
    HPX_TEST_EQ(h.count(), values.size());

    std::sort(values.begin(), values.end());
    for (std::size_t percent = 1; percent <= 100; ++percent)
    {
        std::size_t const rank = (values.size() * percent + 99) / 100;
        std::int64_t const expected = values[rank - 1];
        std::int64_t const actual = h.percentile(percent);

        // small ones are exact
        double const tolerance =
            std::abs(static_cast<double>(expected)) < 128.0 ?
            0.0 :
            std::abs(static_cast<double>(expected)) * 0.01;
        HPX_TEST_LTE(std::abs(static_cast<double>(actual) -
                         static_cast<double>(expected)),
            tolerance);
    }
    HPX_TEST_EQ(h.percentile(100), values.back());
}

void test_refused()
{
    hpx::util::percentile_histogram h;
    auto const refused = [&h](std::size_t const percent) {
        try
        {
            [[maybe_unused]] auto const value = h.percentile(percent);
        }
        catch (hpx::exception const& e)
        {
            return e.get_error() == hpx::error::bad_parameter;
        }
        return false;
    };
    HPX_TEST(refused(50));    // no value yet
    h.add(1);
    HPX_TEST(!refused(50));
    HPX_TEST(refused(0));
    HPX_TEST(refused(101));
}

int main()
{
    using limits = std::numeric_limits<std::int64_t>;

    test_values({0});
    test_values({-1});
    test_values({42, 42, 42});
    test_values({1000003});    // one value is exact, however large
    test_values({(limits::min) (), -1, 0, 1, (limits::max) ()});
    test_values({127, 128, 129, 255, 256, 257, -127, -128, -129});

    // 1 to 1000: the largest percent starts at 990
    std::vector<std::int64_t> numbers;
    for (std::int64_t i = 1; i <= 1000; ++i)
        numbers.push_back(i);
    test_values(numbers);

    // times from microseconds to minutes in nanoseconds, and values of both
    // signs
    std::mt19937 gen(42);
    std::uniform_real_distribution<> exponent(3.0, 11.0);
    std::uniform_int_distribution<std::int64_t> any(-1000000, 1000000);
    std::vector<std::int64_t> times;
    std::vector<std::int64_t> both_signs;
    for (int i = 0; i != 10007; ++i)
    {
        times.push_back(
            static_cast<std::int64_t>(std::pow(10.0, exponent(gen))));
        both_signs.push_back(any(gen));
    }
    test_values(times);
    test_values(both_signs);

    test_refused();
    return hpx::util::report_errors();
}
