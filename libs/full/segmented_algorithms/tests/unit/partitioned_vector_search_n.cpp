//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/execution.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#include <functional>
#include <limits>
#include <stdexcept>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

struct negate_value
{
    int operator()(int v) const
    {
        return -v;
    }
};
struct fail
{
    bool operator()(int, int) const
    {
        throw std::runtime_error("predicate");
    }
};

struct equal_result
{
    bool value;

    operator bool() &&
    {
        return value;
    }
};

struct proxy_equal
{
    equal_result operator()(int a, int b) const
    {
        return {a == b};
    }
};

struct remote_equal
{
    bool operator()(int a, int b) const
    {
        return hpx::get_locality_id() != 0 && a == b;
    }
};

struct throw_on_needle
{
    int operator()(int value) const
    {
        if (value == 123)
            throw std::runtime_error("needle projection");
        return value;
    }
};

int main()
{
    // Force multiple owner-local chunks in a single partition. The run
    // starts in one chunk, fills the next, and finishes in a third.
    hpx::partitioned_vector<int> one(12, 0,
        hpx::container_layout(std::vector<hpx::id_type>{hpx::find_here()}));
    for (int i = 2; i < 9; ++i)
        one[i] = 1;
    HPX_TEST(hpx::parallel::detail::segmented_search_n(hpx::execution::par,
                 one.cbegin(), one.cend(), 7, 1, std::equal_to<int>{},
                 hpx::identity{}, 3) == one.cbegin() + 2);
    HPX_TEST(hpx::parallel::detail::segmented_search_n(hpx::execution::par,
                 one.cbegin(), one.cend(), 8, 1, std::equal_to<int>{},
                 hpx::identity{}, 3) == one.cend());
    auto sites = hpx::find_all_localities();
    std::vector<int> data{0, 0, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 0, 0, 1};
    hpx::partitioned_vector<int> input(
        data.size(), hpx::container_layout(8, sites));
    std::copy(data.begin(), data.end(), input.begin());
    auto b = input.cbegin(), e = input.cend();
    using namespace hpx::execution;
    HPX_TEST(hpx::search_n(b, e, 5, 1) == b + 2);
    HPX_TEST(hpx::search_n(b, e, 5, 1, proxy_equal{}) == b + 2);
    HPX_TEST(hpx::search_n(seq, b + 3, e, 5, 1) == b + 8);
    HPX_TEST(hpx::search_n(par, b + 3, e - 3, 6, 1) == e - 3);
    HPX_TEST(hpx::search_n(seq(task), b, e, 0, 5).get() == b);
    HPX_TEST(hpx::search_n(par(task), b + 1, e, -1, 1).get() == b + 1);
    HPX_TEST(hpx::search_n(par, b, e,
                 (std::numeric_limits<unsigned long long>::max)(), 1) == e);
    HPX_TEST(hpx::search_n(
                 par(task), b, e, 5, 1, std::equal_to<int>{}, negate_value{})
                 .get() == b + 2);
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    HPX_TEST(hpx::search_n(std::execution::seq, b, e, 5, 1) == b + 2);
    HPX_TEST(hpx::search_n(std::execution::par, b, e, 5, 1) == b + 2);
#endif
    namespace ex = hpx::execution::experimental;
    auto scheduler = ex::thread_pool_policy_scheduler(hpx::launch::async);
    auto policy = par(task).on(ex::explicit_scheduler_executor(scheduler));
    auto match = hpx::this_thread::experimental::sync_wait(
        hpx::search_n(policy, b, e, 5, 1));
    HPX_TEST(match && hpx::get<0>(*match) == b + 2);
    auto trivial = hpx::this_thread::experimental::sync_wait(
        hpx::search_n(policy, b, e, 0, 1));
    HPX_TEST(trivial && hpx::get<0>(*trivial) == b);
    auto failed = hpx::search_n(par(task), b, e, 3, 1, fail{});
    bool caught = false;
    try
    {
        failed.get();
    }
    catch (hpx::exception_list const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    auto projection_error = hpx::search_n(
        seq(task), b, e, 1, 123, std::equal_to<int>{}, throw_on_needle{});
    bool caught_projection_error = false;
    try
    {
        projection_error.get();
    }
    catch (hpx::exception_list const&)
    {
        caught_projection_error = true;
    }
    HPX_TEST(caught_projection_error);
    if (sites.size() > 1)
    {
        // A caller-side traversal would never satisfy this predicate.
        hpx::partitioned_vector<int> remote(6, 4,
            hpx::container_layout(std::vector<hpx::id_type>{sites.back()}));
        HPX_TEST(hpx::search_n(remote.cbegin(), remote.cend(), 2, 4,
                     remote_equal{}) == remote.cbegin());
    }
    return hpx::util::report_errors();
}
#endif
