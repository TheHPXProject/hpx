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
#include <forward_list>
#include <iterator>
#include <ranges>
#include <vector>

namespace {
    using iterator = std::counted_iterator<std::vector<int>::iterator>;
    using sentinel = std::default_sentinel_t;
    using range = std::ranges::subrange<iterator, sentinel>;
    using result = hpx::ranges::subrange_t<iterator>;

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

    template <std::size_t N>
    void check_compacted(
        std::vector<int> const& values, std::array<int, N> expected)
    {
        HPX_TEST(std::ranges::equal(values | std::views::take(N), expected));
    }

    template <typename SenderPolicy>
    void test_remove(SenderPolicy& sender_policy)
    {
        namespace tt = hpx::this_thread::experimental;
        std::vector<int> values{1, 2, 3, 2, 4};

        auto validate_result = [&](auto const& r) {
            check_result(r, values, 3);
            check_compacted(values, std::array<int, 3>{{1, 3, 4}});
        };

        validate_result(hpx::ranges::remove(begin(values), sentinel{}, 2));
        values = {1, 2, 3, 2, 4};
        validate_result(
            hpx::ranges::remove(range(begin(values), sentinel{}), 2));
        values = {1, 2, 3, 2, 4};
        validate_result(hpx::ranges::remove(
            hpx::execution::par, begin(values), sentinel{}, 2));
        values = {1, 2, 3, 2, 4};
        validate_result(hpx::ranges::remove(
            hpx::execution::par, range(begin(values), sentinel{}), 2));
        values = {1, 2, 3, 2, 4};
        validate_result(
            hpx::ranges::remove(hpx::execution::par(hpx::execution::task),
                begin(values), sentinel{}, 2)
                .get());
        values = {1, 2, 3, 2, 4};
        validate_result(
            hpx::ranges::remove(hpx::execution::par(hpx::execution::task),
                range(begin(values), sentinel{}), 2)
                .get());
        values = {1, 2, 3, 2, 4};
        validate_result(hpx::get<0>(*tt::sync_wait(
            hpx::ranges::remove(sender_policy, begin(values), sentinel{}, 2))));
        values = {1, 2, 3, 2, 4};
        validate_result(hpx::get<0>(*tt::sync_wait(hpx::ranges::remove(
            sender_policy, range(begin(values), sentinel{}), 2))));
    }

    template <typename SenderPolicy>
    void test_remove_if(SenderPolicy& sender_policy)
    {
        namespace tt = hpx::this_thread::experimental;
        std::vector<int> values{1, 2, 3, 4, 5};
        auto const even = [](int value) { return value % 2 == 0; };

        auto validate_result = [&](auto const& r) {
            check_result(r, values, 3);
            check_compacted(values, std::array<int, 3>{{1, 3, 5}});
        };

        validate_result(
            hpx::ranges::remove_if(begin(values), sentinel{}, even));
        values = {1, 2, 3, 4, 5};
        validate_result(
            hpx::ranges::remove_if(range(begin(values), sentinel{}), even));
        values = {1, 2, 3, 4, 5};
        validate_result(hpx::ranges::remove_if(
            hpx::execution::par, begin(values), sentinel{}, even));
        values = {1, 2, 3, 4, 5};
        validate_result(hpx::ranges::remove_if(
            hpx::execution::par, range(begin(values), sentinel{}), even));
        values = {1, 2, 3, 4, 5};
        validate_result(
            hpx::ranges::remove_if(hpx::execution::par(hpx::execution::task),
                begin(values), sentinel{}, even)
                .get());
        values = {1, 2, 3, 4, 5};
        validate_result(
            hpx::ranges::remove_if(hpx::execution::par(hpx::execution::task),
                range(begin(values), sentinel{}), even)
                .get());
        values = {1, 2, 3, 4, 5};
        validate_result(hpx::get<0>(*tt::sync_wait(hpx::ranges::remove_if(
            sender_policy, begin(values), sentinel{}, even))));
        values = {1, 2, 3, 4, 5};
        validate_result(hpx::get<0>(*tt::sync_wait(hpx::ranges::remove_if(
            sender_policy, range(begin(values), sentinel{}), even))));
    }

    template <typename SenderPolicy>
    void test_unique(SenderPolicy& sender_policy)
    {
        namespace tt = hpx::this_thread::experimental;
        std::vector<int> values{1, 1, 2, 2, 3};

        auto validate_result = [&](auto const& r) {
            check_result(r, values, 3);
            check_compacted(values, std::array<int, 3>{{1, 2, 3}});
        };

        validate_result(hpx::ranges::unique(begin(values), sentinel{}));
        values = {1, 1, 2, 2, 3};
        validate_result(hpx::ranges::unique(range(begin(values), sentinel{})));
        values = {1, 1, 2, 2, 3};
        validate_result(hpx::ranges::unique(
            hpx::execution::par, begin(values), sentinel{}));
        values = {1, 1, 2, 2, 3};
        validate_result(hpx::ranges::unique(
            hpx::execution::par, range(begin(values), sentinel{})));
        values = {1, 1, 2, 2, 3};
        validate_result(
            hpx::ranges::unique(hpx::execution::par(hpx::execution::task),
                begin(values), sentinel{})
                .get());
        values = {1, 1, 2, 2, 3};
        validate_result(
            hpx::ranges::unique(hpx::execution::par(hpx::execution::task),
                range(begin(values), sentinel{}))
                .get());
        values = {1, 1, 2, 2, 3};
        validate_result(hpx::get<0>(*tt::sync_wait(
            hpx::ranges::unique(sender_policy, begin(values), sentinel{}))));
        values = {1, 1, 2, 2, 3};
        validate_result(hpx::get<0>(*tt::sync_wait(hpx::ranges::unique(
            sender_policy, range(begin(values), sentinel{})))));
    }

    template <typename SenderPolicy>
    void test_rotate(SenderPolicy& sender_policy)
    {
        namespace tt = hpx::this_thread::experimental;
        std::vector<int> values{1, 2, 3, 4};

        auto validate_result = [&](auto const& r) {
            check_result(r, values, 2);
            HPX_TEST(
                std::ranges::equal(values, std::array<int, 4>{{3, 4, 1, 2}}));
        };
        auto middle = [&]() { return iterator(values.begin() + 2, 2); };

        validate_result(
            hpx::ranges::rotate(begin(values), middle(), sentinel{}));
        values = {1, 2, 3, 4};
        validate_result(
            hpx::ranges::rotate(range(begin(values), sentinel{}), middle()));
        values = {1, 2, 3, 4};
        validate_result(hpx::ranges::rotate(
            hpx::execution::par, begin(values), middle(), sentinel{}));
        values = {1, 2, 3, 4};
        validate_result(hpx::ranges::rotate(
            hpx::execution::par, range(begin(values), sentinel{}), middle()));
        values = {1, 2, 3, 4};
        validate_result(
            hpx::ranges::rotate(hpx::execution::par(hpx::execution::task),
                begin(values), middle(), sentinel{})
                .get());
        values = {1, 2, 3, 4};
        validate_result(
            hpx::ranges::rotate(hpx::execution::par(hpx::execution::task),
                range(begin(values), sentinel{}), middle())
                .get());

        std::forward_list<int> forward_values{1, 2, 3, 4};
        using forward_iterator =
            std::counted_iterator<std::forward_list<int>::iterator>;
        auto first = [&]() {
            return forward_iterator(forward_values.begin(), 4);
        };
        auto forward_middle = [&]() {
            return forward_iterator(std::next(forward_values.begin(), 2), 2);
        };
        auto check_forward = [&](auto const& r) {
            static_assert(std::same_as<std::decay_t<decltype(r)>,
                hpx::ranges::subrange_t<forward_iterator>>);
            HPX_TEST(r.begin().base() == std::next(forward_values.begin(), 2));
            HPX_TEST(r.end().base() == forward_values.end());
            HPX_TEST(std::ranges::equal(
                forward_values, std::array<int, 4>{{3, 4, 1, 2}}));
        };

        check_forward(hpx::get<0>(*tt::sync_wait(hpx::ranges::rotate(
            sender_policy, first(), forward_middle(), sentinel{}))));
        forward_values = {1, 2, 3, 4};
        check_forward(hpx::get<0>(*tt::sync_wait(hpx::ranges::rotate(
            sender_policy, std::ranges::subrange(first(), sentinel{}),
            forward_middle()))));
    }

    int hpx_main()
    {
        namespace ex = hpx::execution::experimental;
        auto executor = ex::explicit_scheduler_executor(
            ex::thread_pool_policy_scheduler(hpx::launch::async));
        auto sender_policy =
            hpx::execution::par(hpx::execution::task).on(executor);

        test_remove(sender_policy);
        test_remove_if(sender_policy);
        test_unique(sender_policy);
        test_rotate(sender_policy);
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
