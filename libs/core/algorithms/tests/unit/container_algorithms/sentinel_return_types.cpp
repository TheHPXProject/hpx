//  Copyright (c) 2026 Aryan K. Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <forward_list>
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

    struct position_throwing_sentinel
    {
        std::vector<int>::iterator position;
        std::vector<int>::iterator last;

        friend bool operator==(std::vector<int>::iterator const& it,
            position_throwing_sentinel const& sent)
        {
            if (it == sent.position)
                throw std::runtime_error("comparison at position failed");
            return it == sent.last;
        }
    };

    struct gated_sentinel
    {
        std::vector<int>::iterator last;
        hpx::shared_future<void> gate;

        friend bool operator==(
            std::vector<int>::iterator const& it, gated_sentinel const& sent)
        {
            if (sent.gate.wait_for(std::chrono::seconds(2)) !=
                hpx::future_status::ready)
            {
                throw std::runtime_error(
                    "endpoint traversal started in caller");
            }
            return it == sent.last;
        }
    };

    struct move_value
    {
        int value;

        move_value(int value)
          : value(value)
        {
        }

        move_value(move_value const&) = default;
        move_value& operator=(move_value const&) = default;

        move_value(move_value&& other) noexcept
          : value(other.value)
        {
            other.value = 0;
        }

        move_value& operator=(move_value&& other) noexcept
        {
            value = other.value;
            other.value = 0;
            return *this;
        }
    };

    struct value_sentinel
    {
        friend bool operator==(
            std::vector<move_value>::iterator const& it, value_sentinel)
        {
            return it->value == 0;
        }
    };

    struct single_lookup_range
    {
        std::vector<int>& values;
        int begin_calls = 0;
        int end_calls = 0;

        auto begin()
        {
            if (++begin_calls != 1)
                throw std::runtime_error("begin called more than once");
            return values.begin();
        }

        auto end()
        {
            if (++end_calls != 1)
                throw std::runtime_error("end called more than once");
            return values.end();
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

    void test_end_before_mutation()
    {
        std::vector<move_value> values{1, 2, 0};
        auto const remove_one = [](move_value const& value) {
            return value.value == 1;
        };

        auto r = hpx::ranges::remove_if(
            values.begin(), value_sentinel{}, remove_one);
        HPX_TEST(r.begin() == values.begin() + 1);
        HPX_TEST(r.end() == values.begin() + 2);
        HPX_TEST_EQ(values[0].value, 2);
        HPX_TEST_EQ(values[1].value, 0);
    }

    void test_single_bounds_lookup()
    {
        std::vector<int> values{1, 2, 3};
        single_lookup_range rng{values};
        auto f = hpx::ranges::rotate(
            hpx::execution::seq(hpx::execution::task), rng, values.begin() + 1);
        auto r = f.get();
        HPX_TEST(r.begin() == values.begin() + 2);
        HPX_TEST(r.end() == values.end());
        HPX_TEST_EQ(rng.begin_calls, 1);
        HPX_TEST_EQ(rng.end_calls, 1);
    }

    void test_no_mutation_before_end_discovery()
    {
        std::vector<int> values{1, 2, 3, 4};
        auto f = hpx::ranges::rotate(hpx::execution::seq(hpx::execution::task),
            values.begin(), values.begin() + 2,
            position_throwing_sentinel{values.begin() + 2, values.end()});
        try
        {
            f.get();
            HPX_TEST(false);
        }
        catch (hpx::exception_list const&)
        {
        }
        HPX_TEST(std::ranges::equal(values, std::array<int, 4>{{1, 2, 3, 4}}));
    }

    void test_rotate_end_without_first_comparison()
    {
        std::vector<int> values{1, 2, 3, 4};
        auto r = hpx::ranges::rotate(values.begin(), values.end(),
            position_throwing_sentinel{values.begin(), values.end()});
        HPX_TEST(r.begin() == values.begin());
        HPX_TEST(r.end() == values.end());
        HPX_TEST(std::ranges::equal(values, std::array<int, 4>{{1, 2, 3, 4}}));
    }

    void test_scheduler_policy()
    {
        namespace ex = hpx::execution::experimental;
        namespace tt = hpx::this_thread::experimental;

        auto executor = ex::explicit_scheduler_executor(
            ex::thread_pool_policy_scheduler(hpx::launch::async));
        auto const even = [](int value) { return value % 2 == 0; };

        std::vector<int> values{1, 2, 3, 4, 5};
        auto par_policy =
            hpx::execution::par(hpx::execution::task).on(executor);
        auto par_result = tt::sync_wait(hpx::ranges::remove_if(
            par_policy, begin(values), sentinel{}, even));
        check_result(hpx::get<0>(*par_result), values, 3);

        values = {1, 2, 3, 2, 4};
        auto remove_result = tt::sync_wait(hpx::ranges::remove(
            par_policy, range(begin(values), sentinel{}), 2));
        check_result(hpx::get<0>(*remove_result), values, 3);

        values = {1, 1, 2, 2, 3};
        auto unique_result = tt::sync_wait(
            hpx::ranges::unique(par_policy, begin(values), sentinel{}));
        check_result(hpx::get<0>(*unique_result), values, 3);

        std::forward_list<int> forward_values{1, 2, 3, 4};
        using forward_iterator =
            std::counted_iterator<std::forward_list<int>::iterator>;
        auto forward_first = forward_iterator(forward_values.begin(), 4);
        auto forward_middle =
            forward_iterator(std::next(forward_values.begin(), 2), 2);
        auto rotate_result = tt::sync_wait(hpx::ranges::rotate(
            par_policy, forward_first, forward_middle, sentinel{}));
        HPX_TEST(hpx::get<0>(*rotate_result).begin().base() ==
            std::next(forward_values.begin(), 2));
        HPX_TEST(
            hpx::get<0>(*rotate_result).end().base() == forward_values.end());

        values = {1, 2, 3, 4, 5};
        try
        {
            tt::sync_wait(hpx::ranges::remove_if(
                par_policy, begin(values), throwing_sentinel{}, even));
            HPX_TEST(false);
        }
        catch (hpx::exception_list const&)
        {
        }
    }

    void test_single_worker_executor()
    {
        namespace ex = hpx::execution::experimental;
        ex::service_executor executor(ex::service_executor_type::main_thread);
        auto policy = hpx::execution::seq(hpx::execution::task).on(executor);

        std::vector<int> values{1, 2, 3, 4};
        auto f = hpx::ranges::rotate(
            policy, begin(values), iterator(values.begin() + 2, 2), sentinel{});
        check_result(f.get(), values, 2);
        HPX_TEST(std::ranges::equal(values, std::array<int, 4>{{3, 4, 1, 2}}));
    }

    void test_deferred_executor()
    {
        auto policy = hpx::execution::seq(hpx::execution::task)
                          .on(hpx::execution::sequenced_executor{});

        std::vector<int> gated_values{1, 2, 3, 4};
        hpx::promise<void> resume_traversal;
        auto gated_result = hpx::ranges::rotate(policy, gated_values.begin(),
            gated_values.begin() + 2,
            gated_sentinel{
                gated_values.end(), resume_traversal.get_future().share()});
        resume_traversal.set_value();
        HPX_TEST(gated_result.get().end() == gated_values.end());
        HPX_TEST(
            std::ranges::equal(gated_values, std::array<int, 4>{{3, 4, 1, 2}}));

        std::forward_list<int> values{1, 2, 3, 4};
        using forward_iterator =
            std::counted_iterator<std::forward_list<int>::iterator>;
        auto first = forward_iterator(values.begin(), 4);
        auto middle = forward_iterator(std::next(values.begin(), 2), 2);
        auto f = hpx::ranges::rotate(policy, first, middle, sentinel{});

        auto r = f.get();
        HPX_TEST(r.begin().base() == std::next(values.begin(), 2));
        HPX_TEST(r.end().base() == values.end());
        HPX_TEST(std::ranges::equal(values, std::array<int, 4>{{3, 4, 1, 2}}));
    }

    int hpx_main()
    {
        test_remove();
        test_remove_if();
        test_unique();
        test_rotate();
        test_throwing_sentinel();
        test_end_before_mutation();
        test_single_bounds_lookup();
        test_no_mutation_before_end_discovery();
        test_rotate_end_without_first_comparison();
        test_scheduler_policy();
        test_single_worker_executor();
        test_deferred_executor();
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
