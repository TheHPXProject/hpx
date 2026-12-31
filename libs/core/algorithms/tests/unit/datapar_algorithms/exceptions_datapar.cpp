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

std::atomic<bool> has_terminated(false);

[[noreturn]] void on_termination()
{
    has_terminated = true;
    throw terminated();
}

struct throwing_less
{
    template <typename T>
    auto operator()(T const& value) const
    {
        if (throws)
        {
            throw std::runtime_error("throwing_less");
        }
        return value < T(10);
    }

    bool throws = true;
};

enum class outcome
{
    result,
    exception_list,
    terminates
};

template <typename F>
outcome outcome_of(F&& f)
{
    has_terminated = false;
    outcome result = outcome::result;
    try
    {
        if constexpr (hpx::traits::is_future_v<std::invoke_result_t<F&>>)
        {
            f().get();
        }
        else
        {
            f();
        }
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

///////////////////////////////////////////////////////////////////////////////
template <typename Policy, typename Range, typename Pred>
void test_count_if(
    Policy const& policy, Range const& range, Pred pred, outcome const expected)
{
    HPX_TEST(outcome_of([&] {
        return hpx::count_if(policy, range.begin(), range.end(), pred);
    }) == expected);
}

template <typename Policy>
void test_policy(Policy const& policy)
{
    namespace detail = hpx::parallel::detail;

    for (std::size_t const size : {1, 100, 100000})
    {
        std::vector<int> const values(size, 1);
        std::deque<int> const elements(size, 1);

        constexpr bool is_simd = hpx::is_vectorpack_execution_policy_v<Policy>;
        constexpr bool takes_packs = is_simd ||
            detail::parts_call_with_packs_v<
                detail::sequential_count_t<detail::policy_kind_t<Policy>>,
                std::vector<int>::const_iterator,
                hpx::simd_safe_function<throwing_less>, hpx::identity>;

        test_count_if(policy, values, hpx::simd_safe(throwing_less()),
            takes_packs ? outcome::terminates : outcome::exception_list);
        test_count_if(policy, values, throwing_less(),
            is_simd ? outcome::terminates : outcome::exception_list);
        test_count_if(policy, elements, hpx::simd_safe(throwing_less()),
            is_simd ? outcome::terminates : outcome::exception_list);
        test_count_if(policy, values, hpx::simd_safe(throwing_less{false}),
            outcome::result);
    }
}

template <typename Policy>
void test_sync_and_task(Policy const& policy)
{
    test_policy(policy);
    test_policy(policy(hpx::execution::task));
}

int hpx_main()
{
    using namespace hpx::execution;

    hpx::parallel::util::detail::set_parallel_exception_termination_handler(
        &on_termination);
    hpx::parallel::detail::set_exception_list_termination_handler(
        &on_termination);

    test_sync_and_task(seq);
    test_sync_and_task(par);
    test_sync_and_task(par.on(
        hpx::execution::experimental::shared_suspending_fork_join_executor()));
    test_sync_and_task(simd);
    test_sync_and_task(par_simd);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
