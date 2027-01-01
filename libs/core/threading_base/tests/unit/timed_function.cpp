//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks timed_task: a time maps to the largest size whose run time it
// reaches, nano below that (task_size_of_duration), the wrapper has that size and
// keeps the time (get_task_size, get_task_timing), forwards its arguments, and
// the wrappers that forward sizes (the binders, deferred_call, one_shot,
// annotated_function, function_with_size) forward the time as well, and what it
// follows from: the bytes, the operations and what each core costs a loop. A
// function can give its time for the types of its arguments instead
// (get_task_timing_for), which the wrappers forward for the call they make.

#include <hpx/functional.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>

#include <chrono>
#include <cstdint>
#include <type_traits>
#include <utility>

using hpx::chrono::picoseconds;
using hpx::threads::task_size;
using hpx::threads::task_size_and_time;
using hpx::threads::task_size_of_duration;
using hpx::traits::get_task_size;
using hpx::traits::get_task_timing;

namespace {

    // a function with a run time that moving from it clears
    struct cleared_by_move
    {
        explicit cleared_by_move(picoseconds const t) noexcept
          : time(t)
        {
        }
        cleared_by_move(cleared_by_move&& other) noexcept
        {
            other.time = picoseconds(0);
        }
        cleared_by_move(cleared_by_move const&) = delete;
        cleared_by_move& operator=(cleared_by_move&&) = delete;
        cleared_by_move& operator=(cleared_by_move const&) = delete;
        ~cleared_by_move() = default;

        int operator()(int i) const
        {
            return i;
        }

        picoseconds time = picoseconds(0);
    };
}    // namespace

template <>
struct hpx::traits::get_task_timing<cleared_by_move>
{
    static constexpr task_size_and_time call(cleared_by_move const& f) noexcept
    {
        return {task_size::unknown, f.time};
    }
};

namespace {

    // a function whose run time depends on the types of its arguments
    struct timed_by_arguments
    {
        template <typename... Ts>
        void operator()(Ts&&...) const
        {
        }
    };
}    // namespace

namespace {

    // a function of unknown size, which each of its wrappers is given a size
    // for (see below)
    struct sized_by_wrapper
    {
        int operator()(int i) const noexcept
        {
            return i;
        }
    };

    using sized_bind =
        decltype(hpx::bind(sized_by_wrapper{}, hpx::placeholders::_1));
    using sized_bind_front = decltype(hpx::bind_front(sized_by_wrapper{}, 1));
    using sized_bind_back = decltype(hpx::bind_back(sized_by_wrapper{}, 1));
    using sized_deferred =
        decltype(hpx::util::deferred_call(sized_by_wrapper{}, 1));
    using sized_one_shot = decltype(hpx::util::one_shot(sized_by_wrapper{}));
    using sized_timed = decltype(hpx::timed_task(
        sized_by_wrapper{}, std::chrono::nanoseconds(0)));
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
    // (otherwise annotated_function returns the function itself)
    using sized_annotated =
        decltype(hpx::annotated_function(sized_by_wrapper{}, "sized"));
#endif
}    // namespace

#define HPX_TEST_SIZED_WRAPPER(wrapper)                                        \
    template <hpx::threads::task_size Default>                                 \
    struct hpx::traits::get_task_size<wrapper, Default>                        \
    {                                                                          \
        static constexpr threads::task_size value = task_size::large;          \
                                                                               \
        static constexpr threads::task_size call(wrapper const&) noexcept      \
        {                                                                      \
            return value;                                                      \
        }                                                                      \
    } /**/

HPX_TEST_SIZED_WRAPPER(sized_bind);
HPX_TEST_SIZED_WRAPPER(sized_bind_front);
HPX_TEST_SIZED_WRAPPER(sized_bind_back);
HPX_TEST_SIZED_WRAPPER(sized_deferred);
HPX_TEST_SIZED_WRAPPER(sized_one_shot);
HPX_TEST_SIZED_WRAPPER(sized_timed);
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
HPX_TEST_SIZED_WRAPPER(sized_annotated);
#endif

#undef HPX_TEST_SIZED_WRAPPER

// 0.2 ns for each double, 0.1 ns for each other argument
template <typename... Args>
    requires(sizeof...(Args) != 0)
struct hpx::traits::get_task_timing_for<timed_by_arguments, Args...>
{
    static constexpr task_size_and_time call(timed_by_arguments const&) noexcept
    {
        return {task_size::nano,
            picoseconds(
                ((std::is_same_v<std::remove_cvref_t<Args>, double> ? 200 :
                                                                      100) +
                    ...))};
    }
};

namespace {

    int add_one(int i)
    {
        return i + 1;
    }

    void test_task_size_of_duration()
    {
        // no time, no size
        HPX_TEST(task_size_of_duration(picoseconds(0)) == task_size::unknown);
        HPX_TEST(task_size_of_duration(picoseconds(-1)) == task_size::unknown);

        // the largest size whose run time the time reaches, nano below
        HPX_TEST(task_size_of_duration(picoseconds(250)) == task_size::nano);
        HPX_TEST(task_size_of_duration(picoseconds(1000)) == task_size::nano);
        HPX_TEST(task_size_of_duration(picoseconds(30000)) == task_size::nano);
        HPX_TEST(
            task_size_of_duration(picoseconds(100000)) == task_size::small_);
        HPX_TEST(
            task_size_of_duration(picoseconds(5000000)) == task_size::small_);
        HPX_TEST(
            task_size_of_duration(picoseconds(2000000000)) == task_size::large);

        static_assert(
            task_size_of_duration(picoseconds(500)) == task_size::nano);
    }

    template <typename F>
    void check_timed(F const& f, task_size const size, std::int64_t const ps)
    {
        HPX_TEST(get_task_size<F>::call(f) == size);

        // both traits give the same size
        auto const timing = get_task_timing<F>::call(f);
        HPX_TEST(timing.size == size);
        HPX_TEST_EQ(timing.time.count(), ps);
    }

    void test_timed_task()
    {
        auto const t = hpx::timed_task(&add_one, picoseconds(250));
        check_timed(t, task_size::nano, 250);
        HPX_TEST_EQ(t(1), 2);

        // the type alone doesn't know the time
        static_assert(
            hpx::traits::get_task_size_v<decltype(t)> == task_size::unknown);

        // any duration type, kept in picoseconds
        check_timed(hpx::timed_task(&add_one,
                        std::chrono::duration<double, std::nano>(0.75)),
            task_size::nano, 750);
        check_timed(hpx::timed_task(&add_one, std::chrono::nanoseconds(30)),
            task_size::nano, 30000);
        check_timed(hpx::timed_task(&add_one, std::chrono::microseconds(10)),
            task_size::medium, 10000000);

        // no time, no size
        check_timed(hpx::timed_task(&add_one, std::chrono::nanoseconds(0)),
            task_size::unknown, 0);
        check_timed(hpx::timed_task(&add_one, std::chrono::hours(-1)),
            task_size::unknown, 0);

        // beyond the range of picoseconds (about 106 days): saturated
        check_timed(hpx::timed_task(&add_one, std::chrono::hours(24 * 200)),
            task_size::large, (picoseconds::max) ().count());

        // narrower representations: compared without wrapping the range of
        // picoseconds into them
        check_timed(hpx::timed_task(&add_one,
                        std::chrono::duration<std::int32_t, std::pico>(250)),
            task_size::nano, 250);
        check_timed(
            hpx::timed_task(&add_one,
                std::chrono::duration<std::int32_t, std::milli>(1000000000)),
            task_size::large, std::int64_t(1000000000) * 1000000000);
        check_timed(hpx::timed_task(&add_one,
                        std::chrono::duration<std::uint32_t, std::nano>(30)),
            task_size::nano, 30000);

        // floating point times at the end of the range of picoseconds: 2^63
        // is beyond it, 9.2e18 is not
        check_timed(hpx::timed_task(&add_one,
                        std::chrono::duration<double, std::pico>(0x1p63)),
            task_size::large, (picoseconds::max) ().count());
        check_timed(hpx::timed_task(&add_one,
                        std::chrono::duration<double, std::pico>(9.2e18)),
            task_size::large, std::int64_t(9200000000000000000));
        check_timed(hpx::timed_task(&add_one,
                        std::chrono::duration<double, std::nano>(1e17)),
            task_size::large, (picoseconds::max) ().count());

        // functions that say nothing finer than their size
        auto const lambda = [](int i) { return i; };
        check_timed(lambda, task_size::unknown, 0);
        auto const nano = hpx::nano_task(lambda);
        check_timed(nano, task_size::nano, 0);
    }

    void test_wrappers()
    {
        auto const t = hpx::timed_task(&add_one, picoseconds(750));

        auto const bound = hpx::bind(t, hpx::placeholders::_1);
        check_timed(bound, task_size::nano, 750);
        HPX_TEST_EQ(bound(1), 2);

        check_timed(hpx::bind_front(t), task_size::nano, 750);
        check_timed(hpx::bind_back(t), task_size::nano, 750);
        check_timed(hpx::util::deferred_call(t, 1), task_size::nano, 750);
        check_timed(hpx::util::one_shot(t), task_size::nano, 750);
        check_timed(hpx::annotated_function(t, "timed"), task_size::nano, 750);

        // function_with_size: read from a function, or given
        auto const g = [](int i) { return i; };
        check_timed(hpx::threads::detail::with_task_size_of(g, t),
            task_size::nano, 750);
        check_timed(hpx::threads::detail::with_task_size(g, task_size::nano),
            task_size::nano, 0);
        check_timed(
            hpx::threads::detail::with_task_size(
                g, task_size_and_time{task_size::small_, picoseconds(30000)}),
            task_size::small_, 30000);

        // the values are read before the function is moved, so they may be
        // those of the function itself
        cleared_by_move f(picoseconds(750));
        auto const moved =
            hpx::threads::detail::with_task_size_of(std::move(f), f);
        check_timed(moved, task_size::unknown, 750);
    }

    // a size given for the type of a wrapper wins over that of the function
    // inside, in both traits
    void test_sized_wrappers()
    {
        using f = sized_by_wrapper;
        check_timed(f{}, task_size::unknown, 0);
        check_timed(hpx::bind(f{}, hpx::placeholders::_1), task_size::large, 0);
        check_timed(hpx::bind_front(f{}, 1), task_size::large, 0);
        check_timed(hpx::bind_back(f{}, 1), task_size::large, 0);
        check_timed(hpx::util::deferred_call(f{}, 1), task_size::large, 0);
        check_timed(hpx::util::one_shot(f{}), task_size::large, 0);
        check_timed(
            hpx::timed_task(f{}, picoseconds(250)), task_size::large, 250);
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        check_timed(hpx::annotated_function(f{}, "sized"), task_size::large, 0);
#endif
    }

    // what function_with_size isn't given comes from the function it calls
    void test_merged_timing()
    {
        using hpx::threads::detail::with_task_size;
        auto const expect_timing = [](auto const& f,
                                       task_size_and_time const& t) {
            auto const timing =
                get_task_timing<std::decay_t<decltype(f)>>::call(f);
            HPX_TEST(timing.size == t.size);
            HPX_TEST_EQ(timing.time.count(), t.time.count());
            HPX_TEST_EQ(timing.bytes, t.bytes);
            HPX_TEST_EQ(timing.factor, t.factor);
            HPX_TEST_EQ(timing.footprint, t.footprint);
            HPX_TEST_EQ(timing.operations.count(), t.operations.count());
            HPX_TEST(timing.core_cost == t.core_cost);
        };

        task_size_and_time const all{task_size::nano, picoseconds(1000), 16,
            1.5f, 8, picoseconds(300), std::chrono::nanoseconds(700)};
        auto const inner = with_task_size(&add_one, all);
        expect_timing(inner, all);

        // the size isn't taken over
        task_size_and_time expected = all;
        expected.size = task_size::unknown;
        expect_timing(with_task_size(inner, task_size_and_time{}), expected);

        // a time of its own, the bytes of the function
        expected = all;
        expected.size = task_size::small_;
        expected.time = picoseconds(200000);
        expect_timing(
            with_task_size(inner,
                task_size_and_time{task_size::small_, picoseconds(200000)}),
            expected);

        // bytes of its own come with their factor, footprint and operations,
        // also where these are zero
        task_size_and_time bytes;
        bytes.size = task_size::nano;
        bytes.bytes = 32;
        expected = all;
        expected.bytes = 32;
        expected.factor = 0.f;
        expected.footprint = 0;
        expected.operations = picoseconds(0);
        expect_timing(with_task_size(inner, bytes), expected);

        // the other wrappers give everything
        expect_timing(hpx::bind(inner, hpx::placeholders::_1), all);
        expect_timing(hpx::bind_front(inner, 1), all);
        expect_timing(hpx::bind_back(inner, 1), all);
        expect_timing(hpx::util::deferred_call(inner, 1), all);
        expect_timing(hpx::util::one_shot(inner), all);
        expect_timing(hpx::annotated_function(inner, "annotated"), all);

        // at any depth
        expect_timing(hpx::util::one_shot(hpx::bind_back(
                          hpx::bind(inner, hpx::placeholders::_1), 1)),
            all);
    }

    template <typename F>
    void check_core_cost(F const& f, std::chrono::nanoseconds const cost)
    {
        HPX_TEST(get_task_timing<F>::call(f).core_cost == cost);
    }

    // what each core costs a loop with this body
    void test_core_cost()
    {
        std::chrono::nanoseconds const cost(700);
        task_size_and_time timing{task_size::nano, picoseconds(1000)};
        timing.core_cost = cost;

        auto const g = [](int i) { return i; };
        auto const f = hpx::threads::detail::with_task_size(g, timing);
        check_core_cost(g, std::chrono::nanoseconds(0));
        check_core_cost(f, cost);
        check_core_cost(hpx::threads::detail::with_task_size_of(g, f), cost);
        check_core_cost(hpx::annotated_function(f, "core cost"), cost);
        check_core_cost(hpx::threads::large_stack(f), cost);
    }

    template <typename... Args, typename F>
    void check_timing_for(F const& f, std::int64_t const time)
    {
        auto const timing =
            hpx::traits::get_task_timing_for<F, Args...>::call(f);
        HPX_TEST(
            timing.size == (time != 0 ? task_size::nano : task_size::unknown));
        HPX_TEST_EQ(timing.time.count(), time);
    }

    // a function that gives its run time for the types of its arguments
    void test_timing_for_arguments()
    {
        timed_by_arguments const f;
        check_timing_for<int>(f, 100);
        check_timing_for<double>(f, 200);
        check_timing_for<int, double>(f, 300);
        check_timing_for<>(f, 0);

        // the wrappers have the timing of the call they make
        check_timing_for<double>(hpx::annotated_function(f, "timed"), 200);
        check_timing_for<double>(hpx::simd_safe(f), 200);
        check_timing_for<double>(hpx::threads::large_stack(f), 200);
        check_timing_for<double>(hpx::bind_front(f, 1), 300);
        check_timing_for<int>(hpx::bind_back(f, 1.0), 300);
        check_timing_for<int>(
            hpx::annotated_function(hpx::bind_back(f, 1.0), "bound"), 300);

        // a time given to the function wins
        check_timing_for<double>(hpx::timed_task(f, picoseconds(750)), 750);

        // read from a function for the types of the arguments it is called
        // with, not without them
        auto const g = [] {};
        check_timed(hpx::threads::detail::with_task_size_of<double>(g, f),
            task_size::nano, 200);
        check_timed(hpx::threads::detail::with_task_size_of(g, f),
            task_size::unknown, 0);
    }
}    // namespace

int main()
{
    test_task_size_of_duration();
    test_timed_task();
    test_wrappers();
    test_sized_wrappers();
    test_merged_timing();
    test_core_cost();
    test_timing_for_arguments();

    return hpx::util::report_errors();
}
