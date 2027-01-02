//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Exceptions thrown by the predicates of the algorithms that look at one element
// at a time (see exceptions_datapar_tests.hpp).

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <functional>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include "exceptions_datapar_tests.hpp"

template <typename Policy>
void test_policy(Policy const& policy)
{
    test_algorithm<is_small>(
        "count_if", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::count_if(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_large>(
        "find_if", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::find_if(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_small>(
        "find_if_not", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::find_if_not(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_large>(
        "find_last_if", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::find_last_if(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_small>(
        "find_last_if_not", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::find_last_if_not(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_small>(
        "all_of", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::all_of(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_large>(
        "any_of", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::any_of(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_large>(
        "none_of", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::none_of(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_small>(
        "is_partitioned", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::is_partitioned(p, r.begin(), r.end(), f));
        });
}

///////////////////////////////////////////////////////////////////////////////
// An executor that can't run anything.
struct failing_executor
{
    using execution_category = hpx::execution::parallel_execution_tag;

    friend bool operator==(
        failing_executor const&, failing_executor const&) noexcept
    {
        return true;
    }

    friend bool operator!=(
        failing_executor const&, failing_executor const&) noexcept
    {
        return false;
    }

    failing_executor const& context() const noexcept
    {
        return *this;
    }

    void fail() const
    {
        if (out_of_memory)
        {
            throw std::bad_alloc();
        }
        throw std::runtime_error("failing_executor");
    }

    template <typename F, typename... Ts>
    auto async_execute(F&& f, Ts&&... ts) const
    {
        fail();
        return hpx::async(std::forward<F>(f), std::forward<Ts>(ts)...);
    }

    template <typename F, typename Shape, typename... Ts>
    auto bulk_async_execute(F&& f, Shape const& shape, Ts&&... ts) const
    {
        fail();
        return hpx::parallel::execution::bulk_async_execute(
            hpx::execution::parallel_executor(), std::forward<F>(f), shape,
            std::forward<Ts>(ts)...);
    }

    bool out_of_memory = false;
};

template <>
struct hpx::execution::experimental::is_two_way_executor<failing_executor>
  : std::true_type
{
};

template <>
struct hpx::execution::experimental::is_bulk_two_way_executor<failing_executor>
  : std::true_type
{
};

// The operations HPX knows don't throw: with them the caller is told that the
// executor failed, also where the algorithm uses packs.
void test_failing_executor()
{
    std::vector<int> const values(1000000, 1);
    auto const test = [&](char const* name, auto const& algorithm) {
        HPX_TEST_MSG(outcome_of([&] {
            algorithm(hpx::execution::par.on(failing_executor()));
        }) == outcome::exception_list,
            name);

        bool caught = false;
        has_terminated = false;
        try
        {
            algorithm(hpx::execution::par.on(failing_executor{true}));
        }
        catch (std::bad_alloc const&)
        {
            caught = true;
        }
        catch (terminated const&)
        {
            HPX_TEST(has_terminated.load());
        }
        HPX_TEST_MSG(caught, name);
    };

    auto const first = values.begin();
    auto const last = values.end();
    std::vector<int> out(values.size());

    test("count", [&](auto const& p) { hpx::count(p, first, last, 1); });
    test("find_if", [&](auto const& p) {
        hpx::find_if(p, first, last, hpx::bind_back(std::less<int>(), 0));
    });
    test("adjacent_find", [&](auto const& p) {
        hpx::adjacent_find(p, first, last, std::not_equal_to<int>());
    });
    test("equal", [&](auto const& p) { hpx::equal(p, first, last, first); });
    // known for int, the mark holds for all types
    test("equal, marked", [&](auto const& p) {
        hpx::equal(p, first, last, first, hpx::simd_safe(std::equal_to<int>()));
    });
    test("reduce",
        [&](auto const& p) { hpx::reduce(p, first, last, 0, std::plus<>()); });
    test("transform_reduce", [&](auto const& p) {
        hpx::transform_reduce(p, first, last, first, 0);
    });
    test("transform", [&](auto const& p) {
        hpx::transform(p, first, last, out.begin(), std::negate<>());
    });
}

int hpx_main()
{
    test_policies([](auto const& policy) { test_policy(policy); });
    test_failing_executor();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
