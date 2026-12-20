//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The iterators of an empty range may be value-initialized, for instance those
// of an empty std::vector. Those can't be advanced, not even by zero
// (libstdc++'s debug mode rejects that before gcc 13.3). The partitioner used
// to advance them by zero while building the chunks of an empty range, which a
// scheduler executor does even for an empty range.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <vector>

using iterator = std::vector<int>::iterator;

template <typename ExPolicy>
void test_empty_range(ExPolicy const& policy)
{
    HPX_TEST(hpx::for_each(policy, iterator{}, iterator{}, [](int&) {}) ==
        iterator{});
    HPX_TEST(hpx::transform(policy, iterator{}, iterator{}, iterator{},
                 [](int i) { return i; }) == iterator{});
    HPX_TEST(
        hpx::copy(policy, iterator{}, iterator{}, iterator{}) == iterator{});
}

template <typename ExPolicy>
void test_empty_range_async(ExPolicy const& policy)
{
    HPX_TEST(hpx::for_each(policy, iterator{}, iterator{}, [](int&) {}).get() ==
        iterator{});
    HPX_TEST(
        hpx::transform(policy, iterator{}, iterator{}, iterator{}, [](int i) {
            return i;
        }).get() == iterator{});
    HPX_TEST(hpx::copy(policy, iterator{}, iterator{}, iterator{}).get() ==
        iterator{});
}

void test_empty_range_scheduler()
{
    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;

    auto exec = ex::explicit_scheduler_executor(
        ex::thread_pool_policy_scheduler<hpx::launch>(hpx::launch::async));

    test_empty_range(hpx::execution::par.on(exec));

    auto const policy = hpx::execution::par(hpx::execution::task).on(exec);
    HPX_TEST(hpx::get<0>(
                 *tt::sync_wait(ex::just(iterator{}, iterator{}, [](int&) {}) |
                     hpx::for_each(policy))) == iterator{});
    HPX_TEST(
        hpx::get<0>(*tt::sync_wait(ex::just(iterator{}, iterator{}, iterator{},
                                       [](int i) { return i; }) |
            hpx::transform(policy))) == iterator{});
    tt::sync_wait(
        ex::just(iterator{}, iterator{}, iterator{}) | hpx::copy(policy));
}

int hpx_main()
{
    test_empty_range(hpx::execution::seq);
    test_empty_range(hpx::execution::par);
    test_empty_range(hpx::execution::par_unseq);
    test_empty_range_async(hpx::execution::par(hpx::execution::task));
    test_empty_range_scheduler();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
