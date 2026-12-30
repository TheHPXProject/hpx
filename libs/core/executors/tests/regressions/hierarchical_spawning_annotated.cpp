//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// to_hierarchical_spawning returned an annotating_executor unchanged. A
// parallel_executor that got its annotation first still combined the tasks of a
// bulk operation then, and tasks that wait for each other never finished. For a
// parallel_executor itself it lost the annotation.

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/runtime.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <string>
#include <type_traits>
#include <utility>

namespace ex = hpx::execution::experimental;

// Runs more tasks than there are worker threads, each waits until all have
// started. Returns whether all of them ran at the same time: the wait gives up
// after a while, so that a failure doesn't hang the test.
template <typename Executor>
bool all_run_at_once(Executor const& exec)
{
    std::size_t const tasks = 3 * hpx::get_num_worker_threads();
    auto const give_up =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);

    std::atomic<std::size_t> started(0);
    std::atomic<std::size_t> met(0);
    hpx::parallel::execution::bulk_sync_execute(
        exec,
        [&](std::size_t) {
            started.fetch_add(1, std::memory_order_relaxed);
            while (started.load(std::memory_order_relaxed) != tasks)
            {
                if (std::chrono::steady_clock::now() > give_up)
                {
                    return;
                }
                hpx::this_thread::yield();
            }
            met.fetch_add(1, std::memory_order_relaxed);
        },
        tasks);
    return met.load(std::memory_order_relaxed) == tasks;
}

template <typename Executor>
void test_annotated(Executor&& exec)
{
    auto hierarchical =
        hpx::execution::to_hierarchical_spawning(HPX_FORWARD(Executor, exec));
    HPX_TEST(all_run_at_once(hierarchical));
    HPX_TEST_EQ(
        std::string(ex::get_annotation(hierarchical)), std::string("a name"));

    // the way back gives the executor it started with
    auto const combining =
        hpx::execution::to_non_hierarchical_spawning(HPX_MOVE(hierarchical));
    static_assert(std::is_same_v<std::decay_t<decltype(combining)>,
        std::decay_t<Executor>>);
    HPX_TEST_EQ(
        std::string(ex::get_annotation(combining)), std::string("a name"));
}

// both conversions can be constant expressions
constexpr ex::annotating_executor<hpx::execution::parallel_executor>
    constant_annotated(hpx::execution::parallel_executor(), "a name");
constexpr auto constant_hierarchical =
    hpx::execution::to_hierarchical_spawning(constant_annotated);
[[maybe_unused]] constexpr auto constant_combining =
    hpx::execution::to_non_hierarchical_spawning(constant_hierarchical);

int hpx_main()
{
    hpx::execution::parallel_executor const exec;

    // an annotating_executor in every configuration, as a non-const lvalue, a
    // const one and an rvalue
    ex::annotating_executor<hpx::execution::parallel_executor> annotated(
        exec, "a name");
    test_annotated(annotated);
    test_annotated(std::as_const(annotated));
    test_annotated(ex::annotating_executor<hpx::execution::parallel_executor>(
        exec, "a name"));

    // with_annotation gives an annotating_executor only if HPX is built
    // without thread descriptions, a parallel_executor otherwise: both keep
    // the name
    test_annotated(ex::with_annotation(exec, "a name"));

    HPX_TEST_EQ(std::string(ex::get_annotation(constant_hierarchical)),
        std::string("a name"));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
