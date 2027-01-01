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
#include <functional>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#include <stdexcept>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

struct compare_magnitude
{
    bool operator()(int a, int b) const
    {
        return a == -b;
    }
};

struct throw_on_compare
{
    bool operator()(int, int) const
    {
        throw std::runtime_error("comparison");
    }
};

struct remote_equal
{
    bool operator()(int a, int b) const
    {
        return hpx::get_locality_id() != 0 && a == b;
    }
};

int main()
{
    // The two matches overlap a block boundary inside a single partition.
    hpx::partitioned_vector<int> single(12, 0,
        hpx::container_layout(std::vector<hpx::id_type>{hpx::find_here()}));
    std::vector<int> values_for_blocks{0, 1, 2, 3, 0, 1, 2, 3, 0, 0, 0, 0};
    std::copy(
        values_for_blocks.begin(), values_for_blocks.end(), single.begin());
    HPX_TEST(hpx::parallel::detail::segmented_subsequence<true>(
                 hpx::execution::par, single.cbegin(), single.cend(),
                 single.cbegin() + 1, single.cbegin() + 4, std::equal_to<int>{},
                 2) == single.cbegin() + 5);
    auto sites = hpx::find_all_localities();
    // The first and last matches span partition boundaries; they overlap.
    std::vector<int> values{9, 4, 1, 2, 1, 2, 1, 2, 8, 0};
    hpx::partitioned_vector<int> input(
        values.size(), hpx::container_layout(5, sites));
    std::copy(values.begin(), values.end(), input.begin());
    std::reverse(sites.begin(), sites.end());
    std::vector<int> keys{9, 1, 2, 1, 2, 9};
    hpx::partitioned_vector<int> pattern(
        keys.size(), hpx::container_layout(3, sites));
    std::copy(keys.begin(), keys.end(), pattern.begin());

    auto a = input.cbegin(), b = input.cend();
    auto x = pattern.cbegin() + 1, y = pattern.cend() - 1;
    auto expected = a +
        (std::find_end(
             values.begin(), values.end(), keys.begin() + 1, keys.end() - 1) -
            values.begin());
    using namespace hpx::execution;
    HPX_TEST(hpx::find_end(a, b, x, y) == expected);
    HPX_TEST(hpx::find_end(par, a + 1, b - 1, x, y) == expected);
    HPX_TEST(hpx::find_end(seq(task), a, b, x, y).get() == expected);
    HPX_TEST(hpx::find_end(par(task), a, b, x, y).get() == expected);
    HPX_TEST(hpx::find_end(seq, a, b, x, x) == b);
    HPX_TEST(hpx::find_end(par, a, a + 2, x, y) == a + 2);
    HPX_TEST(hpx::find_end(par, a, b, x - 1, y + 1) == b);

#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    HPX_TEST(hpx::find_end(std::execution::seq, a, b, x, y) == expected);
    HPX_TEST(hpx::find_end(std::execution::par, a, b, x, y) == expected);
#endif
    namespace ex = hpx::execution::experimental;
    auto scheduler = ex::thread_pool_policy_scheduler(hpx::launch::async);
    auto policy = par(task).on(ex::explicit_scheduler_executor(scheduler));
    auto match = hpx::this_thread::experimental::sync_wait(
        hpx::find_end(policy, a, b, x, y));
    HPX_TEST(match && hpx::get<0>(*match) == expected);
    auto trivial = hpx::this_thread::experimental::sync_wait(
        hpx::find_end(policy, a, b, x, x));
    HPX_TEST(trivial && hpx::get<0>(*trivial) == b);
    std::transform(
        keys.begin(), keys.end(), pattern.begin(), [](int v) { return -v; });
    HPX_TEST(hpx::find_end(par, a, b, x, y, compare_magnitude{}) == expected);
    auto failure = hpx::find_end(par(task), a, b, x, y, throw_on_compare{});
    bool caught = false;
    try
    {
        failure.get();
    }
    catch (hpx::exception_list const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    if (sites.size() > 1)
    {
        // A caller-side traversal would never satisfy this predicate.
        hpx::partitioned_vector<int> remote(6, 4,
            hpx::container_layout(std::vector<hpx::id_type>{sites.front()}));
        HPX_TEST(hpx::find_end(remote.cbegin(), remote.cend(), remote.cbegin(),
                     remote.cbegin() + 2, remote_equal{}) == remote.cend() - 2);
    }
    return hpx::util::report_errors();
}
#endif
