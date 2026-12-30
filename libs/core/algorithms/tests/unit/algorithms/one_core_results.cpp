//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Algorithms whose chunks return a result, on one core: the only chunk runs
// through the executor's sync_execute, and its result and its exceptions
// arrive as those of several chunks do.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <new>
#include <numeric>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

std::atomic<std::size_t> sync_calls(0);

// Counts the loops that run through sync_execute.
struct counting_executor : hpx::execution::parallel_executor
{
    using base_type = hpx::execution::parallel_executor;

    template <typename F, typename... Ts>
    decltype(auto) sync_execute(F&& f, Ts&&... ts) const
    {
        ++sync_calls;
        return base_type::sync_execute(
            std::forward<F>(f), std::forward<Ts>(ts)...);
    }
};

namespace hpx::execution::experimental {

    template <>
    struct is_one_way_executor<counting_executor> : std::true_type
    {
    };

    template <>
    struct is_two_way_executor<counting_executor> : std::true_type
    {
    };

    template <>
    struct is_bulk_one_way_executor<counting_executor> : std::true_type
    {
    };

    template <>
    struct is_bulk_two_way_executor<counting_executor> : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

template <typename Policy, typename F, typename Expected>
void test_result(Policy const& policy, F const& f, Expected const& expected)
{
    sync_calls = 0;
    HPX_TEST(f(policy) == expected);
    HPX_TEST_EQ(sync_calls.load(), std::size_t(1));
}

template <typename Policy>
void test_results(Policy const& policy, std::size_t const count)
{
    std::vector<int> v(count);
    std::iota(v.begin(), v.end(), 1);
    auto const b = v.begin();
    auto const e = v.end();
    auto const odd = [](int const i) { return i % 2 != 0; };
    auto const positive = [](int const i) { return i > 0; };

    test_result(
        policy, [&](auto const& p) { return hpx::reduce(p, b, e, 0); },
        std::accumulate(b, e, 0));
    test_result(
        policy, [&](auto const& p) { return hpx::count(p, b, e, 1); },
        std::count(b, e, 1));
    test_result(
        policy, [&](auto const& p) { return hpx::count_if(p, b, e, odd); },
        std::count_if(b, e, odd));
    test_result(
        policy, [&](auto const& p) { return hpx::min_element(p, b, e); }, b);
    test_result(
        policy, [&](auto const& p) { return hpx::max_element(p, b, e); },
        e - 1);
    test_result(
        policy, [&](auto const& p) { return hpx::all_of(p, b, e, positive); },
        true);
    test_result(
        policy, [&](auto const& p) { return hpx::any_of(p, b, e, positive); },
        true);
    // (the operation has to be commutative)
    std::vector<std::string> strings(count);
    std::transform(
        b, e, strings.begin(), [](int const i) { return std::to_string(i); });
    test_result(
        policy,
        [&](auto const& p) {
            return hpx::transform_reduce(
                p, b, e, std::string(),
                [](std::string const& lhs, std::string const& rhs) {
                    return (std::max) (lhs, rhs);
                },
                [](int const i) { return std::to_string(i); });
        },
        *std::max_element(strings.begin(), strings.end()));
}

// The sync_execute of the fork_join_executor takes only functions returning
// void, these loops don't use it.
template <typename Executor>
void test_executor(Executor const& exec)
{
    auto const policy = hpx::execution::par.on(exec).with(
        hpx::execution::experimental::num_cores(1));
    std::vector<int> v(100);
    std::iota(v.begin(), v.end(), 1);

    HPX_TEST_EQ(hpx::reduce(policy, v.begin(), v.end(), 0), 5050);
    HPX_TEST_EQ(hpx::count(policy, v.begin(), v.end(), 7), 1);
    HPX_TEST(hpx::max_element(policy, v.begin(), v.end()) == v.end() - 1);
}

template <typename Policy>
void test_exceptions(Policy const& policy)
{
    std::vector<int> const v(100, 1);

    bool caught = false;
    try
    {
        hpx::count_if(policy, v.begin(), v.end(),
            [](int) -> bool { throw std::runtime_error("test"); });
    }
    catch (hpx::exception_list const& e)
    {
        caught = true;
        HPX_TEST_EQ(e.size(), std::size_t(1));
    }
    HPX_TEST(caught);

    caught = false;
    try
    {
        hpx::count_if(policy, v.begin(), v.end(),
            [](int) -> bool { throw std::bad_alloc(); });
    }
    catch (std::bad_alloc const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
}

int hpx_main()
{
    hpx::execution::experimental::num_cores const one_core(1);
    auto const par = hpx::execution::par.on(counting_executor()).with(one_core);
    auto const par_unseq =
        hpx::execution::par_unseq.on(counting_executor()).with(one_core);

    for (std::size_t const count : {2, 3, 100, 5000})
    {
        test_results(par, count);
        test_results(par_unseq, count);
    }
    test_exceptions(par);

    test_executor(hpx::execution::experimental::fork_join_executor());
    test_executor(hpx::execution::experimental::scheduler_executor(
        hpx::execution::experimental::thread_pool_scheduler()));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
