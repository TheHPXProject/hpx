//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/exception.hpp>
#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <numeric>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
hpx::thread::id async_test(int passed_through)
{
    HPX_TEST_EQ(passed_through, 42);
    return hpx::this_thread::get_id();
}

void apply_test(hpx::latch& l, hpx::thread::id& id, int passed_through)
{
    HPX_TEST_EQ(passed_through, 42);
    id = hpx::this_thread::get_id();
    l.count_down(1);
}

void async_bulk_test(
    int, hpx::thread::id const& tid, int passed_through)    //-V813
{
    HPX_TEST_NEQ(tid, hpx::this_thread::get_id());
    HPX_TEST_EQ(passed_through, 42);
}

///////////////////////////////////////////////////////////////////////////////
using hpx::execution::experimental::dependency_graph;
using job_type = dependency_graph::size_type;

// three nodes of 2, 3 and 2 jobs; the second depends on the first, the third
// on both
dependency_graph make_graph()
{
    dependency_graph g;
    g.add_node(2, {});
    g.add_node(3, {0});
    g.add_node(2, {0, 1});
    g.finish();
    return g;
}

dependency_graph const* current_graph = nullptr;
std::array<std::atomic<int>, 7> job_runs;
std::atomic<bool> job_order_broken(false);

void reset_jobs(dependency_graph const& g)
{
    HPX_TEST_EQ(g.jobs(), job_runs.size());
    current_graph = &g;
    for (auto& runs : job_runs)
    {
        runs.store(0);
    }
    job_order_broken.store(false);
}

// a job runs once, after all jobs of the nodes its node depends on
void run_job(job_type job)
{
    dependency_graph const& g = *current_graph;
    for (job_type const p : g.predecessors(g.node_of(job)))
    {
        for (job_type j = g.first_job(p); j != g.last_job(p); ++j)
        {
            if (job_runs[j].load(std::memory_order_acquire) == 0)
            {
                job_order_broken.store(true);
            }
        }
    }
    job_runs[job].fetch_add(1, std::memory_order_release);
}

void check_jobs()
{
    HPX_TEST(!job_order_broken.load());
    for (auto const& runs : job_runs)
    {
        HPX_TEST_EQ(runs.load(), 1);
    }
}

// runs the jobs of a graph level by level
template <typename Run, typename Graph>
void run_levels(Run&& run, Graph const& graph)
{
    hpx::execution::experimental::level_order<Graph> const order(graph);
    for (std::uint32_t level = 0; level != order.levels(); ++level)
    {
        run(order.jobs_of_level(level));
    }
}

void async_dependent_test(
    job_type job, hpx::thread::id const& tid, int passed_through)    //-V813
{
    HPX_TEST_NEQ(tid, hpx::this_thread::get_id());
    HPX_TEST_EQ(passed_through, 42);
    run_job(job);
}

///////////////////////////////////////////////////////////////////////////////
template <typename Executor>
void test_apply(Executor& exec)
{
    hpx::latch l(2);
    hpx::thread::id id;

    hpx::parallel::execution::post(
        exec, &apply_test, std::ref(l), std::ref(id), 42);
    l.arrive_and_wait();

    HPX_TEST_NEQ(id, hpx::this_thread::get_id());
}

template <typename Executor>
void test_sync(Executor&& exec)
{
    HPX_TEST(hpx::parallel::execution::sync_execute(exec, &async_test, 42) !=
        hpx::this_thread::get_id());
}

template <typename Executor>
void test_async(Executor&& exec)
{
    HPX_TEST(
        hpx::parallel::execution::async_execute(exec, &async_test, 42).get() !=
        hpx::this_thread::get_id());
}

template <typename Executor>
void test_bulk_sync(Executor&& exec)
{
    hpx::thread::id tid = hpx::this_thread::get_id();

    std::vector<int> v(107);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    hpx::parallel::execution::bulk_sync_execute(
        exec, hpx::bind(&async_bulk_test, _1, tid, _2), v, 42);
    hpx::parallel::execution::bulk_sync_execute(
        exec, &async_bulk_test, v, tid, 42);
}

template <typename Executor>
void test_bulk_async(Executor&& exec)
{
    hpx::thread::id tid = hpx::this_thread::get_id();

    std::vector<int> v(107);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    hpx::when_all(hpx::parallel::execution::bulk_async_execute(
                      exec, hpx::bind(&async_bulk_test, _1, tid, _2), v, 42))
        .get();
    hpx::when_all(hpx::parallel::execution::bulk_async_execute(
                      exec, &async_bulk_test, v, tid, 42))
        .get();
}

template <typename Executor>
void test_bulk_sync_dependent(Executor&& exec)
{
    hpx::thread::id tid = hpx::this_thread::get_id();
    dependency_graph const g = make_graph();

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    reset_jobs(g);
    hpx::parallel::execution::bulk_sync_execute_dependent(
        exec, hpx::bind(&async_dependent_test, _1, tid, _2), g, 42);
    check_jobs();

    reset_jobs(g);
    hpx::parallel::execution::bulk_sync_execute_dependent(
        exec, &async_dependent_test, g, tid, 42);
    check_jobs();
}

template <typename Executor>
void test_bulk_async_dependent(Executor&& exec)
{
    hpx::thread::id tid = hpx::this_thread::get_id();
    dependency_graph const g = make_graph();

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    reset_jobs(g);
    hpx::parallel::execution::bulk_async_execute_dependent(
        exec, hpx::bind(&async_dependent_test, _1, tid, _2), g, 42)
        .get();
    check_jobs();

    reset_jobs(g);
    hpx::parallel::execution::bulk_async_execute_dependent(
        exec, &async_dependent_test, g, tid, 42)
        .get();
    check_jobs();
}

std::atomic<std::size_t> count_apply(0);
std::atomic<std::size_t> count_sync(0);
std::atomic<std::size_t> count_async(0);
std::atomic<std::size_t> count_bulk_sync(0);
std::atomic<std::size_t> count_bulk_async(0);
std::atomic<std::size_t> count_bulk_sync_dependent(0);
std::atomic<std::size_t> count_bulk_async_dependent(0);

template <typename Executor>
void test_executor(std::array<std::size_t, 7> expected)
{
    using execution_category =
        hpx::traits::executor_execution_category_t<Executor>;

    HPX_TEST((std::is_same_v<hpx::execution::parallel_execution_tag,
        execution_category>) );

    count_apply.store(0);
    count_sync.store(0);
    count_async.store(0);
    count_bulk_sync.store(0);
    count_bulk_async.store(0);
    count_bulk_sync_dependent.store(0);
    count_bulk_async_dependent.store(0);

    Executor exec;

    test_apply(exec);
    test_sync(exec);
    test_async(exec);
    test_bulk_sync(exec);
    test_bulk_async(exec);
    test_bulk_sync_dependent(exec);
    test_bulk_async_dependent(exec);

    HPX_TEST_EQ(expected[0], count_apply.load());
    HPX_TEST_EQ(expected[1], count_sync.load());
    HPX_TEST_EQ(expected[2], count_async.load());
    HPX_TEST_EQ(expected[3], count_bulk_sync.load());
    HPX_TEST_EQ(expected[4], count_bulk_async.load());
    HPX_TEST_EQ(expected[5], count_bulk_sync_dependent.load());
    HPX_TEST_EQ(expected[6], count_bulk_async_dependent.load());
}

///////////////////////////////////////////////////////////////////////////////
struct test_async_executor1
{
    using execution_category = hpx::execution::parallel_execution_tag;

    template <typename F, typename... Ts>
    decltype(auto) async_execute(F&& f, Ts&&... ts) const
    {
        ++count_async;

        auto policy = hpx::launch::async;
        auto hint = policy.hint();
        hint.runs_as_child_mode(hpx::threads::thread_execution_hint::none);
        policy.set_hint(hint);

        return hpx::async(policy, std::forward<F>(f), std::forward<Ts>(ts)...);
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<test_async_executor1>
  : std::true_type
{
};

struct test_async_executor2 : test_async_executor1
{
    using execution_category = hpx::execution::parallel_execution_tag;

    template <typename F, typename... Ts>
    decltype(auto) sync_execute(F&& f, Ts&&... ts) const
    {
        ++count_sync;

        auto policy = hpx::launch::async;
        auto hint = policy.hint();
        hint.runs_as_child_mode(hpx::threads::thread_execution_hint::none);
        policy.set_hint(hint);

        return hpx::async(policy, std::forward<F>(f), std::forward<Ts>(ts)...)
            .get();
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<test_async_executor2>
  : std::true_type
{
};

struct test_async_executor3 : test_async_executor1
{
    using execution_category = hpx::execution::parallel_execution_tag;

    template <typename F, typename Shape, typename... Ts>
    decltype(auto) bulk_sync_execute(F f, Shape const& shape, Ts&&... ts) const
    {
        ++count_bulk_sync;

        auto policy = hpx::launch::async;
        auto hint = policy.hint();
        hint.runs_as_child_mode(hpx::threads::thread_execution_hint::none);
        policy.set_hint(hint);

        std::vector<hpx::future<void>> results;
        for (auto const& elem : shape)
        {
            results.push_back(hpx::async(policy, f, elem, ts...));
        }
        hpx::when_all(results).get();
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<test_async_executor3>
  : std::true_type
{
};

struct test_async_executor4 : test_async_executor1
{
    using execution_category = hpx::execution::parallel_execution_tag;

    template <typename F, typename Shape, typename... Ts>
    decltype(auto) bulk_async_execute(F f, Shape const& shape, Ts&&... ts) const
    {
        ++count_bulk_async;

        auto policy = hpx::launch::async;
        auto hint = policy.hint();
        hint.runs_as_child_mode(hpx::threads::thread_execution_hint::none);
        policy.set_hint(hint);

        std::vector<hpx::future<void>> results;
        for (auto const& elem : shape)
        {
            results.push_back(hpx::async(policy, f, elem, ts...));
        }
        return results;
    }
};

namespace hpx::execution::experimental {

    template <>
    struct is_two_way_executor<test_async_executor4> : std::true_type
    {
    };

    template <>
    struct is_bulk_two_way_executor<test_async_executor4> : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

struct test_async_executor5 : test_async_executor1
{
    using execution_category = hpx::execution::parallel_execution_tag;

    template <typename F, typename... Ts>
    decltype(auto) post(F&& f, Ts&&... ts) const
    {
        ++count_apply;
        hpx::post(std::forward<F>(f), std::forward<Ts>(ts)...);
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<test_async_executor5>
  : std::true_type
{
};

// runs the jobs of each level of a graph on threads of their own
template <typename F, typename Graph, typename... Ts>
void run_levels_async(F& f, Graph const& graph, Ts&... ts)
{
    auto policy = hpx::launch::async;
    auto hint = policy.hint();
    hint.runs_as_child_mode(hpx::threads::thread_execution_hint::none);
    policy.set_hint(hint);

    run_levels(
        [&](auto const& jobs) {
            std::vector<hpx::future<void>> results;
            for (auto const job : jobs)
            {
                results.push_back(hpx::async(policy, f, job, ts...));
            }
            // wait for the whole level, then report the exceptions of all
            // its jobs
            hpx::wait_all_nothrow(results);
            hpx::exception_list exceptions;
            for (auto& result : results)
            {
                if (result.has_exception())
                {
                    exceptions.add(result.get_exception_ptr());
                }
            }
            if (exceptions.size() != 0)
            {
                throw exceptions;
            }
        },
        graph);
}

struct test_async_executor6 : test_async_executor1
{
    using execution_category = hpx::execution::parallel_execution_tag;

    template <typename F, typename Graph, typename... Ts>
    void bulk_sync_execute_dependent(F f, Graph const& graph, Ts&&... ts) const
    {
        ++count_bulk_sync_dependent;
        run_levels_async(f, graph, ts...);
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<test_async_executor6>
  : std::true_type
{
};

struct test_async_executor7 : test_async_executor1
{
    using execution_category = hpx::execution::parallel_execution_tag;

    template <typename F, typename Graph, typename... Ts>
    hpx::future<void> bulk_async_execute_dependent(
        F f, Graph const& graph, Ts&&... ts) const
    {
        ++count_bulk_async_dependent;
        return hpx::async([f, &graph, ts...]() mutable {
            run_levels_async(f, graph, ts...);
        });
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<test_async_executor7>
  : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    test_executor<test_async_executor1>({{0, 0, 461, 0, 0, 0, 0}});
    test_executor<test_async_executor2>({{0, 1, 460, 0, 0, 0, 0}});
    test_executor<test_async_executor3>({{0, 0, 219, 14, 0, 0, 0}});
    test_executor<test_async_executor4>({{0, 0, 247, 0, 2, 0, 0}});
    test_executor<test_async_executor5>({{1, 0, 460, 0, 0, 0, 0}});
    test_executor<test_async_executor6>({{0, 0, 433, 0, 0, 4, 0}});
    test_executor<test_async_executor7>({{0, 0, 445, 0, 0, 0, 2}});

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // By default, this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
