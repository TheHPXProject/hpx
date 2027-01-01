//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#if defined(HPX_HAVE_STATIC_LINKING)
#include <hpx/include/partitioned_vector.hpp>
#else
#include <hpx/include/partitioned_vector_predef.hpp>
#endif
#include <hpx/include/runtime.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICIES)
#include <execution>
#endif

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

struct matches_offset
{
    bool operator()(int x, int y) const
    {
        return x == y + 60;
    }
};

struct matches_on_remote_owner
{
    bool operator()(int x, int y) const
    {
        return x == y && hpx::get_locality_id() != 0;
    }
};

struct failing_match
{
    bool operator()(int, int) const
    {
        throw std::runtime_error("find_first_of comparison");
    }
};

int main()
{
    auto sites = hpx::find_all_localities();
    hpx::partitioned_vector<int> input(12, 0, hpx::container_layout(4, sites));
    std::reverse(sites.begin(), sites.end());
    hpx::partitioned_vector<int> needles(
        8, 50, hpx::container_layout(3, sites));
    input[0] = 99;
    input[3] = 17;
    input[8] = 42;
    needles[0] = 99;
    needles[1] = 42;
    needles[6] = 17;
    needles[7] = -43;
    auto b = input.begin();
    auto n = needles.begin();
    using namespace hpx::execution;
    HPX_TEST(hpx::find_first_of(b + 1, b + 11, n + 1, n + 7) == b + 3);
    HPX_TEST(
        hpx::find_first_of(par, b + 1, input.end(), n + 1, n + 6) == b + 8);
    HPX_TEST(
        hpx::find_first_of(seq(task), b + 4, b + 8, n, needles.end()).get() ==
        b + 8);
    HPX_TEST(hpx::find_first_of(
                 par(task), b + 1, b + 10, n, needles.end(), matches_offset{})
                 .get() == b + 3);
    HPX_TEST(hpx::find_first_of(par, b, b, n, needles.end()) == b);
    HPX_TEST(hpx::find_first_of(seq, b, input.end(), n, n) == input.end());
    HPX_TEST(
        hpx::find_first_of(seq, input.cbegin(), input.cend(),
            needles.cbegin() + 1, needles.cend() - 1) == input.cbegin() + 3);
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICIES)
    HPX_TEST(hpx::find_first_of(
                 std::execution::seq, b, input.end(), n + 1, n + 7) == b + 3);
    HPX_TEST(hpx::find_first_of(
                 std::execution::par, b, input.end(), n + 1, n + 7) == b + 3);
#endif
    namespace ex = hpx::execution::experimental;
    using local_policy = decltype(par(task).on(ex::scheduler_executor(
        ex::thread_pool_policy_scheduler(hpx::launch::async))));
    static_assert(
        !hpx::parallel::detail::segmented_execution_policy<local_policy>);
    auto scheduler_policy = par(task).on(ex::explicit_scheduler_executor(
        ex::thread_pool_policy_scheduler(hpx::launch::async)));
    auto sender =
        hpx::find_first_of(scheduler_policy, b + 1, input.end(), n + 1, n + 7);
    static_assert(ex::sender<decltype(sender)>);
    auto found = hpx::this_thread::experimental::sync_wait(std::move(sender));
    HPX_TEST(found && hpx::get<0>(*found) == b + 3);

    if (sites.size() > 1)
    {
        input[11] = 50;
        HPX_TEST(hpx::find_first_of(par, b + 10, input.end(), n + 2, n + 4,
                     matches_on_remote_owner{}) == b + 11);
    }
    auto failed = hpx::find_first_of(
        par(task), b, input.end(), n, needles.end(), failing_match{});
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
    return hpx::util::report_errors();
}
#endif
