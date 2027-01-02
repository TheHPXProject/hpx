//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An exception thrown by a function that is called with packs terminates the
// program, whether the policy asks for packs or the algorithm chose them. If
// the function is called with the elements the caller gets the exception. The
// termination handlers are replaced by one that throws, so that one run can
// test all cases.

#pragma once

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <deque>
#include <exception>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
struct terminated
{
};

inline std::atomic<bool> has_terminated(false);

[[noreturn]] inline void on_termination()
{
    has_terminated = true;
    throw terminated();
}

///////////////////////////////////////////////////////////////////////////////
// What the calls of the functions below were given.
inline std::atomic<bool> called(false);
inline std::atomic<bool> called_with_packs(false);

inline void set_flag(std::atomic<bool>& flag)
{
    if (!flag.load(std::memory_order_relaxed))
    {
        flag = true;
    }
}

template <typename T>
void record_call(bool const throws)
{
    set_flag(called);
    if constexpr (!std::is_arithmetic_v<T>)
    {
        set_flag(called_with_packs);
    }
    if (throws)
    {
        throw std::runtime_error("record_call");
    }
}

// The functions given to the algorithms: predicates, comparisons, a reduction
// and a conversion. HPX knows none of them. The searches get the ones that are
// false for all elements of the test: they look at the whole range.
struct is_small
{
    template <typename T>
    auto operator()(T const& value) const
    {
        record_call<T>(throws);
        return value < T(10);
    }

    bool throws = true;
};

struct is_large
{
    template <typename T>
    auto operator()(T const& value) const
    {
        record_call<T>(throws);
        return value > T(10);
    }

    bool throws = true;
};

struct is_same_value
{
    template <typename T>
    auto operator()(T const& lhs, T const& rhs) const
    {
        record_call<T>(throws);
        return lhs == rhs;
    }

    bool throws = true;
};

struct is_other_value
{
    template <typename T>
    auto operator()(T const& lhs, T const& rhs) const
    {
        record_call<T>(throws);
        return lhs != rhs;
    }

    bool throws = true;
};

struct sum_of
{
    template <typename T>
    T operator()(T const& lhs, T const& rhs) const
    {
        record_call<T>(throws);
        return lhs + rhs;
    }

    bool throws = true;
};

struct next_value
{
    template <typename T>
    T operator()(T const& value) const
    {
        record_call<T>(throws);
        return value + T(1);
    }

    bool throws = true;
};

///////////////////////////////////////////////////////////////////////////////
enum class outcome
{
    result,
    exception_list,
    terminates
};

template <typename F>
outcome outcome_of(F&& f)
{
    called = false;
    called_with_packs = false;
    has_terminated = false;
    outcome result = outcome::result;
    try
    {
        f();
    }
    catch (hpx::exception_list const&)
    {
        result = outcome::exception_list;
    }
    catch (terminated const&)
    {
        HPX_TEST(has_terminated.load());
    }
    return has_terminated ? outcome::terminates : result;
}

// Waits for the result of an algorithm.
template <typename T>
void finish(T&& result)
{
    if constexpr (hpx::traits::is_future_v<std::decay_t<T>>)
    {
        result.get();
    }
}

///////////////////////////////////////////////////////////////////////////////
// Tests algorithm(policy, range, f), where F is one of the functions above.
// takes_packs says that an exception has to terminate the program even if this
// call of the algorithm gets by without packs.
template <typename F, typename Policy, typename Algorithm>
void test_algorithm(char const* name, Policy const& policy,
    Algorithm const& algorithm, bool takes_packs = false)
{
    constexpr bool is_simd = hpx::is_vectorpack_execution_policy_v<Policy>;

    // whether the algorithm calls the marked function with packs is a property
    // of the types only
    std::vector<int> const many_values(10000, 1);
    HPX_TEST_MSG(outcome_of([&] {
        algorithm(policy, many_values, hpx::simd_safe(F{false}));
    }) == outcome::result,
        name);
    takes_packs = takes_packs || is_simd || called_with_packs;

    for (std::size_t const size : {1, 100, 10000})
    {
        std::vector<int> const values(size, 1);
        std::deque<int> const elements(size, 1);

        auto test = [&](auto const& range, auto mark, bool const terminates) {
            // the function may not be called at all for short ranges
            HPX_TEST_MSG(outcome_of([&] {
                algorithm(policy, range, mark(F{false}));
            }) == outcome::result,
                name);
            outcome const expected = !called ? outcome::result :
                terminates                   ? outcome::terminates :
                                               outcome::exception_list;

            HPX_TEST_MSG(outcome_of([&] {
                algorithm(policy, range, mark(F{}));
            }) == expected,
                name);
        };

        auto const marked = [](F f) { return hpx::simd_safe(f); };
        auto const unmarked = [](F f) { return f; };
        test(values, marked, takes_packs);
        test(values, unmarked, is_simd);
        if constexpr (!is_simd)
        {
            // (the vectorpack policies may give single elements to operations
            // of the backends that are noexcept: the program terminates there,
            // the handler is not called)
            test(elements, marked, false);
        }
    }
}

///////////////////////////////////////////////////////////////////////////////
// Calls test_policy(policy) with the policies to test.
template <typename TestPolicy>
void test_policies(TestPolicy const& test_policy)
{
    using namespace hpx::execution;

    hpx::parallel::util::detail::set_parallel_exception_termination_handler(
        &on_termination);
    hpx::parallel::detail::set_exception_list_termination_handler(
        &on_termination);

    auto const test_sync_and_task = [&](auto const& policy) {
        test_policy(policy);
        test_policy(policy(hpx::execution::task));
    };

    test_sync_and_task(seq);
    test_sync_and_task(par);
    test_sync_and_task(par.on(
        hpx::execution::experimental::shared_suspending_fork_join_executor()));
    test_sync_and_task(simd);
    test_sync_and_task(par_simd);
}
