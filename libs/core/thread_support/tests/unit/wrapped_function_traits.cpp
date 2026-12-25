//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A wrapper of a function (see hpx::traits::wrapped_function_traits) has the
// task size, time, bytes, footprint, operations' time, core cost and stack size
// of the function it wraps, and performs the same builtin operation. It also
// has an underlying function (see hpx::traits::underlying_function), the one it
// wraps.

#include <hpx/config.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_support.hpp>

#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>

///////////////////////////////////////////////////////////////////////////////
// a wrapper as other libraries put around the functions users give them
template <typename F>
struct wrapper
{
    F f;

    template <typename... Ts>
    decltype(auto) operator()(Ts&&... ts) const
    {
        return f(std::forward<Ts>(ts)...);
    }
};

template <typename F>
struct hpx::traits::wrapped_function_traits<wrapper<F>>
{
    using type = F;

    static constexpr F const& unwrap(wrapper<F> const& w) noexcept
    {
        return w.f;
    }
};

// a wrapper that declares the function it wraps with its members
template <typename F>
class member_wrapper
{
public:
    using wrapped_function_type = F;

    explicit member_wrapper(F f)
      : f_(std::move(f))
    {
    }

    F const& wrapped_function() const noexcept
    {
        return f_;
    }

    template <typename... Ts>
    decltype(auto) operator()(Ts&&... ts) const
    {
        return f_(std::forward<Ts>(ts)...);
    }

private:
    F f_;
};

// a wrapper with members that also has a specialization, which wins
struct overridden_wrapper
{
    using wrapped_function_type = std::less<std::string>;

    std::less<std::string> const& wrapped_function() const noexcept
    {
        return f;
    }

    std::less<std::string> f;
    std::less<int> g;
};

template <>
struct hpx::traits::wrapped_function_traits<overridden_wrapper>
{
    using type = std::less<int>;

    static constexpr std::less<int> const& unwrap(
        overridden_wrapper const& w) noexcept
    {
        return w.g;
    }
};

// a function whose size, time and bytes are known only at run time
struct sized_function
{
    hpx::threads::task_size size;
    std::size_t bytes;

    void operator()(int) const {}
};

template <hpx::threads::task_size Size>
struct hpx::traits::get_task_size<sized_function, Size>
{
    static constexpr threads::task_size value = threads::task_size::unknown;

    static constexpr threads::task_size call(sized_function const& f) noexcept
    {
        return f.size;
    }
};

template <>
struct hpx::traits::get_task_time<sized_function>
{
    static constexpr hpx::chrono::picoseconds call(
        sized_function const& f) noexcept
    {
        return hpx::chrono::picoseconds(
            static_cast<hpx::chrono::picoseconds::rep>(f.bytes * 1000));
    }
};

template <>
struct hpx::traits::get_task_bytes<sized_function>
{
    static constexpr std::size_t call(sized_function const& f) noexcept
    {
        return f.bytes;
    }
};

template <>
struct hpx::traits::get_task_bytes_factor<sized_function>
{
    static constexpr float call(sized_function const&) noexcept
    {
        return 2.f;
    }
};

template <>
struct hpx::traits::get_task_footprint<sized_function>
{
    static constexpr std::size_t call(sized_function const& f) noexcept
    {
        return f.bytes * 4;
    }
};

template <>
struct hpx::traits::get_task_operations_time<sized_function>
{
    static constexpr hpx::chrono::picoseconds call(
        sized_function const& f) noexcept
    {
        return hpx::chrono::picoseconds(
            static_cast<hpx::chrono::picoseconds::rep>(f.bytes * 500));
    }
};

template <>
struct hpx::traits::get_task_core_cost<sized_function>
{
    static constexpr std::chrono::nanoseconds call(
        sized_function const& f) noexcept
    {
        return std::chrono::nanoseconds(
            static_cast<std::chrono::nanoseconds::rep>(f.bytes * 10));
    }
};

template <hpx::threads::thread_stacksize Default>
struct hpx::traits::get_stack_size<sized_function, Default>
{
    static constexpr threads::thread_stacksize value =
        threads::thread_stacksize::large;

    static constexpr threads::thread_stacksize call(
        sized_function const&) noexcept
    {
        return value;
    }
};

// a function whose timing depends on the types of its arguments
struct timed_by_argument
{
    template <typename T>
    void operator()(T&&) const
    {
    }
};

template <typename Arg>
struct hpx::traits::get_task_timing_for<timed_by_argument, Arg>
{
    static constexpr threads::task_size_and_time call(
        timed_by_argument const&) noexcept
    {
        threads::task_size_and_time timing;
        timing.size = threads::task_size::nano;
        timing.time = hpx::chrono::picoseconds(
            std::is_floating_point_v<std::remove_cvref_t<Arg>> ? 500 : 250);
        timing.bytes = sizeof(Arg);
        return timing;
    }
};

// a wrapper that gives a size to calls of a function that has none
struct unsized_function
{
    void operator()(int) const {}
};

template <typename... Args>
struct hpx::traits::get_task_size_for<wrapper<unsized_function>, Args...>
{
    static constexpr threads::task_size value = threads::task_size::unknown;

    static constexpr threads::task_size call(
        wrapper<unsized_function> const&) noexcept
    {
        return threads::task_size::small_;
    }
};

using hpx::threads::task_size;
using hpx::threads::thread_stacksize;

///////////////////////////////////////////////////////////////////////////////
static_assert(hpx::traits::wrapping_function<wrapper<std::less<>>>);
static_assert(!hpx::traits::wrapping_function<wrapper<std::less<>> const>);
static_assert(!hpx::traits::wrapping_function<std::less<>>);
static_assert(
    std::is_same_v<hpx::traits::wrapped_function_t<wrapper<int>>, int>);

// the type of the wrapped function has no qualifiers
static_assert(
    std::is_same_v<hpx::traits::wrapped_function_t<wrapper<std::less<> const>>,
        std::less<>>);
static_assert(std::is_same_v<
    hpx::traits::wrapped_function_t<wrapper<std::plus<int> const&>>,
    std::plus<int>>);
static_assert(hpx::traits::get_task_size_for<wrapper<std::plus<int> const>, int,
                  int>::value == task_size::nano);
static_assert(hpx::traits::is_typed_builtin_operation<
    wrapper<std::less<int> const&>>::value);

// wrappers declared with members
static_assert(hpx::traits::wrapping_function<member_wrapper<std::less<>>>);
static_assert(
    !hpx::traits::wrapping_function<member_wrapper<std::less<>> const>);
static_assert(std::is_same_v<
    hpx::traits::wrapped_function_t<member_wrapper<std::plus<int>>>,
    std::plus<int>>);
static_assert(hpx::traits::get_task_size_for<member_wrapper<std::less<int>>,
                  int, int>::value == task_size::nano);
static_assert(
    hpx::traits::get_task_size_for<wrapper<member_wrapper<std::plus<>>>, int,
        int>::value == task_size::nano);

// a specialization wins over the members
static_assert(
    std::is_same_v<hpx::traits::wrapped_function_t<overridden_wrapper>,
        std::less<int>>);
static_assert(
    hpx::traits::get_task_size_for<overridden_wrapper, int, int>::value ==
    task_size::nano);

// builtin operations
static_assert(
    hpx::traits::is_transparent_builtin_operation<wrapper<std::less<>>>::value);
static_assert(
    hpx::traits::is_typed_builtin_operation<wrapper<std::plus<int>>>::value);
static_assert(!hpx::traits::is_typed_builtin_operation<
    wrapper<std::plus<std::string>>>::value);
static_assert(hpx::traits::is_memory_bound_builtin_operation<
    wrapper<std::less<int>>>::value);
static_assert(!hpx::traits::is_memory_bound_builtin_operation<
    wrapper<std::divides<int>>>::value);
static_assert(hpx::traits::is_typed_builtin_operation<
    wrapper<wrapper<std::less<int>>>>::value);

// the size of a call
static_assert(hpx::traits::get_task_size_for<wrapper<std::less<int>>,
                  int const&, int const&>::value == task_size::nano);
static_assert(hpx::traits::get_task_size_for<wrapper<std::less<>> const&,
                  double, double>::value == task_size::nano);
static_assert(hpx::traits::get_task_size_for<wrapper<std::less<>>, std::string,
                  std::string>::value == task_size::unknown);
static_assert(hpx::traits::get_task_size_for<wrapper<wrapper<std::plus<>>>, int,
                  int>::value == task_size::nano);

// the size given to the wrapped function
static_assert(
    hpx::traits::get_task_size_v<wrapper<sized_function>, task_size::small_> ==
    task_size::unknown);
static_assert(
    hpx::traits::get_task_size_v<wrapper<std::less<>>, task_size::small_> ==
    task_size::small_);

// the stack size of the wrapped function
static_assert(hpx::traits::get_stack_size_v<wrapper<sized_function>> ==
    thread_stacksize::large);
static_assert(
    hpx::traits::get_stack_size_v<member_wrapper<sized_function> const&> ==
    thread_stacksize::large);
static_assert(hpx::traits::get_stack_size_v<wrapper<std::less<>>> ==
    thread_stacksize::unknown);
static_assert(hpx::traits::get_stack_size_v<wrapper<std::less<>>,
                  thread_stacksize::huge> == thread_stacksize::huge);

// the underlying function of a declared wrapper is the one it wraps
static_assert(hpx::traits::has_underlying_function<wrapper<std::less<>>>);
static_assert(
    !hpx::traits::has_underlying_function<wrapper<std::less<>> const>);
static_assert(!hpx::traits::has_underlying_function<std::less<>>);
static_assert(std::is_same_v<
    hpx::traits::underlying_function_t<wrapper<std::plus<int> const&>>,
    std::plus<int>>);
static_assert(
    std::is_same_v<hpx::traits::underlying_function_t<overridden_wrapper>,
        std::less<int>>);

///////////////////////////////////////////////////////////////////////////////
void test_run_time_values()
{
    wrapper<sized_function> const w{sized_function{task_size::medium, 16}};
    wrapper<wrapper<sized_function>> const ww{w};

    HPX_TEST(hpx::traits::get_task_size<wrapper<sized_function>>::call(w) ==
        task_size::medium);
    HPX_TEST(hpx::traits::get_task_size<wrapper<sized_function> const>::call(
                 w) == task_size::medium);
    HPX_TEST(hpx::traits::get_task_size<wrapper<wrapper<sized_function>>>::call(
                 ww) == task_size::medium);
    HPX_TEST(
        (hpx::traits::get_task_size_for<wrapper<sized_function>, int>::call(
             w) == task_size::medium));

    HPX_TEST(hpx::traits::get_task_time<wrapper<sized_function>>::call(w) ==
        hpx::chrono::picoseconds(16000));
    HPX_TEST_EQ(
        hpx::traits::get_task_bytes<wrapper<sized_function>>::call(w), 16u);
    HPX_TEST_EQ(
        hpx::traits::get_task_bytes<wrapper<wrapper<sized_function>>>::call(ww),
        16u);
    HPX_TEST_EQ(
        hpx::traits::get_task_bytes_factor<wrapper<sized_function>>::call(w),
        2.f);

    HPX_TEST_EQ(
        hpx::traits::get_task_footprint<wrapper<wrapper<sized_function>>>::call(
            ww),
        64u);
    HPX_TEST(hpx::traits::get_task_operations_time<
                 wrapper<wrapper<sized_function>>>::call(ww) ==
        hpx::chrono::picoseconds(8000));
    HPX_TEST(
        hpx::traits::get_task_core_cost<wrapper<wrapper<sized_function>>>::call(
            ww) == std::chrono::nanoseconds(160));
    HPX_TEST(hpx::traits::get_stack_size<wrapper<sized_function>>::call(w) ==
        thread_stacksize::large);

    member_wrapper<sized_function> const m(
        sized_function{task_size::small_, 8});
    HPX_TEST(hpx::traits::get_task_size<member_wrapper<sized_function>>::call(
                 m) == task_size::small_);
    HPX_TEST_EQ(
        hpx::traits::get_task_bytes<member_wrapper<sized_function>>::call(m),
        8u);
    HPX_TEST_EQ(&hpx::traits::unwrap_function(m), &m.wrapped_function());

    overridden_wrapper const o{};
    HPX_TEST_EQ(&hpx::traits::unwrap_function(o), &o.g);

    HPX_TEST_EQ(
        &hpx::traits::get_underlying_function(m), &m.wrapped_function());
    HPX_TEST_EQ(&hpx::traits::get_underlying_function(o), &o.g);
}

template <typename... Args, typename F>
constexpr hpx::threads::task_size_and_time timing_for(F const& f)
{
    return hpx::traits::get_task_timing_for<F, Args...>::call(f);
}

// The timing of a call with arguments of given types
void test_timing_for_arguments()
{
    // a function without a specialization gives what the other traits give
    sized_function const f{task_size::medium, 16};
    for (auto const& timing : {timing_for<int>(f), timing_for<>(f),
             hpx::traits::get_task_timing_for<sized_function const&, int>::call(
                 f),
             timing_for<int>(wrapper<sized_function>{f}),
             timing_for<int>(member_wrapper<wrapper<sized_function>>(
                 wrapper<sized_function>{f}))})
    {
        HPX_TEST(timing.size == task_size::medium);
        HPX_TEST(timing.time == hpx::chrono::picoseconds(16000));
        HPX_TEST_EQ(timing.bytes, std::size_t(16));
        HPX_TEST_EQ(timing.factor, 2.f);
        HPX_TEST_EQ(timing.footprint, std::size_t(64));
        HPX_TEST(timing.operations == hpx::chrono::picoseconds(8000));
        HPX_TEST(timing.core_cost == std::chrono::nanoseconds(160));
    }

    static_assert(timing_for<int, int>(std::less<>()).size == task_size::nano);
    static_assert(timing_for<int, int>(std::less<>()).time.count() == 0);
    static_assert(timing_for<std::string, std::string>(std::less<>()).size ==
        task_size::unknown);

    // a specialization gives another timing for each type
    constexpr timed_by_argument t{};
    static_assert(timing_for<double&>(t).time.count() == 500);
    static_assert(timing_for<double&>(t).bytes == sizeof(double));
    static_assert(timing_for<int const&>(t).time.count() == 250);
    static_assert(timing_for<int const&>(t).size == task_size::nano);

    // but none for a call without arguments
    static_assert(timing_for<>(t).size == task_size::unknown);

    // through wrappers and qualified types
    constexpr wrapper<timed_by_argument> wt{t};
    static_assert(timing_for<double&>(wt).time.count() == 500);
    static_assert(timing_for<double&>(wt).bytes == sizeof(double));
    static_assert(
        timing_for<int>(wrapper<wrapper<timed_by_argument>>{wt}).time.count() ==
        250);
    static_assert(
        hpx::traits::get_task_timing_for<wrapper<timed_by_argument> const&,
            double>::call(wt)
            .time.count() == 500);

    // the size a wrapper knows itself, if the function has none
    static_assert(
        timing_for<int>(unsized_function()).size == task_size::unknown);
    static_assert(
        timing_for<int>(wrapper<unsized_function>()).size == task_size::small_);
}

int main()
{
    test_run_time_values();
    test_timing_for_arguments();
    return hpx::util::report_errors();
}
