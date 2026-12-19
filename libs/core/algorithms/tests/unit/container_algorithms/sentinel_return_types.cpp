//  Copyright (c) 2026 Aryan K. Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <stdexcept>
#include <vector>

namespace {
    using iterator = std::counted_iterator<std::vector<int>::iterator>;
    using sentinel = std::default_sentinel_t;
    using range = std::ranges::subrange<iterator, sentinel>;
    using result = hpx::ranges::subrange_t<iterator>;

    struct throwing_sentinel
    {
        friend bool operator==(iterator const&, throwing_sentinel)
        {
            throw std::runtime_error("sentinel comparison failed");
        }
    };

    iterator begin(std::vector<int>& values)
    {
        return iterator(values.begin(),
            static_cast<std::iter_difference_t<iterator>>(values.size()));
    }

    template <typename Result>
    void check_result(
        Result const& r, std::vector<int> const& values, std::size_t new_size)
    {
        static_assert(std::same_as<Result, result>);
        HPX_TEST(r.begin().base() == values.begin() + new_size);
        HPX_TEST(r.end().base() == values.end());
    }

    void test_remove()
    {
        std::vector<int> values{1, 2, 3, 2, 4};
        auto r = hpx::ranges::remove(begin(values), sentinel{}, 2);
        check_result(r, values, 3);
        HPX_TEST(std::ranges::equal(
            values | std::views::take(3), std::array<int, 3>{{1, 3, 4}}));

        values = {1, 2, 3, 2, 4};
        r = hpx::ranges::remove(
            hpx::execution::par, range(begin(values), sentinel{}), 2);
        check_result(r, values, 3);

        values = {1, 2, 3, 2, 4};
        auto f = hpx::ranges::remove(hpx::execution::par(hpx::execution::task),
            begin(values), sentinel{}, 2);
        check_result(f.get(), values, 3);
    }

    void test_remove_if()
    {
        std::vector<int> values{1, 2, 3, 4, 5};
        auto const even = [](int value) { return value % 2 == 0; };

        auto r = hpx::ranges::remove_if(begin(values), sentinel{}, even);
        check_result(r, values, 3);
        HPX_TEST(std::ranges::equal(
            values | std::views::take(3), std::array<int, 3>{{1, 3, 5}}));

        values = {1, 2, 3, 4, 5};
        r = hpx::ranges::remove_if(
            hpx::execution::par, range(begin(values), sentinel{}), even);
        check_result(r, values, 3);

        values = {1, 2, 3, 4, 5};
        auto f =
            hpx::ranges::remove_if(hpx::execution::par(hpx::execution::task),
                begin(values), sentinel{}, even);
        check_result(f.get(), values, 3);
    }

    void test_unique()
    {
        std::vector<int> values{1, 1, 2, 2, 3};
        auto r = hpx::ranges::unique(begin(values), sentinel{});
        check_result(r, values, 3);
        HPX_TEST(std::ranges::equal(
            values | std::views::take(3), std::array<int, 3>{{1, 2, 3}}));

        values = {1, 1, 2, 2, 3};
        r = hpx::ranges::unique(
            hpx::execution::par, range(begin(values), sentinel{}));
        check_result(r, values, 3);

        values = {1, 1, 2, 2, 3};
        auto f = hpx::ranges::unique(hpx::execution::par(hpx::execution::task),
            begin(values), sentinel{});
        check_result(f.get(), values, 3);
    }

    void test_rotate()
    {
        std::vector<int> values{1, 2, 3, 4};
        auto r = hpx::ranges::rotate(
            begin(values), iterator(values.begin() + 2, 2), sentinel{});
        check_result(r, values, 2);
        HPX_TEST(std::ranges::equal(values, std::vector<int>{3, 4, 1, 2}));

        values = {1, 2, 3, 4};
        r = hpx::ranges::rotate(hpx::execution::par,
            range(begin(values), sentinel{}), iterator(values.begin() + 2, 2));
        check_result(r, values, 2);

        values = {1, 2, 3, 4};
        auto f = hpx::ranges::rotate(hpx::execution::par(hpx::execution::task),
            begin(values), iterator(values.begin() + 2, 2), sentinel{});
        check_result(f.get(), values, 2);
    }

    void test_throwing_sentinel()
    {
        std::vector<int> values;
        auto const keep = [](int) { return false; };

        try
        {
            hpx::ranges::remove_if(begin(values), throwing_sentinel{}, keep);
            HPX_TEST(false);
        }
        catch (hpx::exception_list const&)
        {
        }

        auto f =
            hpx::ranges::remove_if(hpx::execution::seq(hpx::execution::task),
                begin(values), throwing_sentinel{}, keep);
        try
        {
            f.get();
            HPX_TEST(false);
        }
        catch (hpx::exception_list const&)
        {
        }
    }

    int hpx_main()
    {
        test_remove();
        test_remove_if();
        test_unique();
        test_rotate();
        test_throwing_sentinel();
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
