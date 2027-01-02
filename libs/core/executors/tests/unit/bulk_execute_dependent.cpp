//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// bulk_sync_execute_dependent and bulk_async_execute_dependent: each job runs
// once, after all jobs of the nodes its node depends on.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/program_options.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using hpx::execution::experimental::dependency_graph;
using size_type = dependency_graph::size_type;

unsigned int seed = std::random_device{}();

// A random graph: each node has one to four jobs and depends on up to three
// of the 30 nodes added before it.
dependency_graph make_graph(size_type nodes, unsigned int graph_seed)
{
    std::mt19937 r(graph_seed);
    std::uniform_int_distribution<size_type> job_count(1, 4);
    std::uniform_int_distribution<int> predecessor_count(0, 3);

    dependency_graph g;
    std::vector<size_type> predecessors;
    for (size_type t = 0; t != nodes; ++t)
    {
        predecessors.clear();
        if (t != 0)
        {
            std::uniform_int_distribution<size_type> earlier(
                t > 30 ? t - 30 : 0, t - 1);
            for (int k = predecessor_count(r); k != 0; --k)
            {
                size_type const p = earlier(r);
                if (std::find(predecessors.begin(), predecessors.end(), p) ==
                    predecessors.end())
                {
                    predecessors.push_back(p);
                }
            }
        }
        g.add_node(job_count(r), predecessors);
    }
    g.finish();
    return g;
}

// Records the runs of the jobs of a graph and checks their order.
struct job_record
{
    explicit job_record(dependency_graph const& g)
      : graph(g)
      , runs(new std::atomic<int>[g.jobs()])
      , finished(new std::atomic<bool>[g.jobs()])
    {
        for (size_type j = 0; j != g.jobs(); ++j)
        {
            runs[j] = 0;
            finished[j] = false;
        }
    }

    // Run a job: all jobs of the nodes its node depends on have finished.
    void run(size_type job, int offset)
    {
        HPX_TEST_EQ(offset, 42);
        for (size_type const p : graph.predecessors(graph.node_of(job)))
        {
            for (size_type j = graph.first_job(p); j != graph.last_job(p); ++j)
            {
                if (!finished[j].load(std::memory_order_acquire))
                {
                    order_broken = true;
                }
            }
        }
        ++runs[job];
        finished[job].store(true, std::memory_order_release);
    }

    void check_order() const
    {
        HPX_TEST(!order_broken);
        for (size_type j = 0; j != graph.jobs(); ++j)
        {
            HPX_TEST_EQ(runs[j].load(), 1);
        }
    }

    dependency_graph const& graph;
    std::unique_ptr<std::atomic<int>[]> runs;
    std::unique_ptr<std::atomic<bool>[]> finished;
    std::atomic<bool> order_broken{false};
};

template <typename Executor>
void test_graph(Executor&& exec, dependency_graph const& g)
{
    namespace ex = hpx::parallel::execution;

    {
        job_record record(g);
        ex::bulk_sync_execute_dependent(
            exec,
            [&record](size_type job, int offset) { record.run(job, offset); },
            g, 42);
        record.check_order();
    }

    {
        job_record record(g);
        auto f = ex::bulk_async_execute_dependent(
            exec,
            [&record](size_type job, int offset) { record.run(job, offset); },
            g, 42);
        f.get();
        record.check_order();
    }
}

// A job that throws is reported to the caller, and the operation still
// completes.
template <typename Executor>
void test_exception(Executor&& exec, dependency_graph const& g)
{
    namespace ex = hpx::parallel::execution;
    size_type const failing = g.jobs() / 2;

    auto f = [failing](size_type job) {
        if (job == failing)
        {
            throw std::runtime_error("job failed");
        }
    };

    bool caught = false;
    try
    {
        ex::bulk_sync_execute_dependent(exec, f, g);
    }
    catch (std::exception const&)
    {
        caught = true;
    }
    HPX_TEST(caught);

    caught = false;
    try
    {
        ex::bulk_async_execute_dependent(exec, f, g).get();
    }
    catch (std::exception const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
}

// Keep the first root unfinished while later ready entries are exhausted.
// The blocked entry must be found after the root finally completes.
template <typename Executor>
void test_late_blocker(Executor&& exec)
{
    if (hpx::get_num_worker_threads() < 2)
    {
        return;
    }

    namespace ex = hpx::parallel::execution;
    constexpr size_type ready_nodes = 64;

    dependency_graph graph;
    graph.add_node(1, {});
    graph.add_node(1, {});
    graph.add_node(1, {1, 0});
    for (size_type i = 0; i != ready_nodes; ++i)
    {
        graph.add_node(1, {1});
    }
    graph.finish();

    job_record record(graph);
    std::atomic<bool> root_started{false};
    std::atomic<bool> timed_out{false};
    std::atomic<size_type> ready_done{0};

    auto body = [&](size_type job) {
        if (job == 0)
        {
            root_started.store(true, std::memory_order_release);
            auto const deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (ready_done.load(std::memory_order_acquire) != ready_nodes)
            {
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    timed_out.store(true);
                    break;
                }
                std::this_thread::yield();
            }
        }
        else if (job == 1)
        {
            auto const deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!root_started.load(std::memory_order_acquire))
            {
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    timed_out.store(true);
                    break;
                }
                std::this_thread::yield();
            }
        }
        else if (job >= 3)
        {
            ready_done.fetch_add(1, std::memory_order_acq_rel);
        }
        record.run(job, 42);
    };
    ex::bulk_async_execute_dependent(exec, body, graph).get();
    HPX_TEST(!timed_out.load());
    HPX_TEST_EQ(ready_done.load(), ready_nodes);
    record.check_order();
}

// A graph that releases jobs while it runs, without nodes: the cells of a
// grid, cell (i, j) after the cells (i - 1, j) and (i, j - 1). It is a
// job_graph but not a static_job_graph, so the executors run it in waves
// (the fallback of the customization points).
struct grid_graph
{
    class run_state
    {
    public:
        explicit run_state(grid_graph const& g)
          : graph(g)
          , waiting(std::make_unique<std::atomic<int>[]>(
                std::size_t(g.rows) * g.columns))
        {
            for (size_type i = 0; i != g.rows; ++i)
            {
                for (size_type j = 0; j != g.columns; ++j)
                {
                    waiting[i * g.columns + j] = (i != 0) + (j != 0);
                }
            }
        }

        template <typename Sink>
        void ready(Sink&& sink) const
        {
            if (graph.rows != 0 && graph.columns != 0)
            {
                sink(size_type(0), size_type(1));
            }
        }

        template <typename Sink>
        void finish(size_type job, Sink&& sink)
        {
            size_type const i = job / graph.columns;
            size_type const j = job % graph.columns;
            if (i + 1 != graph.rows)
            {
                release(job + graph.columns, sink);
            }
            if (j + 1 != graph.columns)
            {
                release(job + 1, sink);
            }
        }

    private:
        template <typename Sink>
        void release(size_type job, Sink& sink)
        {
            if (--waiting[job] == 0)
            {
                sink(job, job + 1);
            }
        }

        grid_graph const& graph;
        std::unique_ptr<std::atomic<int>[]> waiting;
    };

    run_state start() const
    {
        return run_state(*this);
    }

    size_type rows;
    size_type columns;
};

static_assert(hpx::execution::experimental::job_graph<grid_graph>);
static_assert(!hpx::execution::experimental::static_job_graph<grid_graph>);
static_assert(hpx::execution::experimental::static_job_graph<dependency_graph>);

// Records the runs of the cells of a grid and checks their order.
struct grid_record
{
    explicit grid_record(grid_graph const& g)
      : graph(g)
      , runs(std::make_unique<std::atomic<int>[]>(
            std::size_t(g.rows) * g.columns))
      , finished(std::make_unique<std::atomic<bool>[]>(
            std::size_t(g.rows) * g.columns))
    {
    }

    void run(size_type job, int offset)
    {
        HPX_TEST_EQ(offset, 42);
        size_type const i = job / graph.columns;
        size_type const j = job % graph.columns;
        if ((i != 0 &&
                !finished[job - graph.columns].load(
                    std::memory_order_acquire)) ||
            (j != 0 && !finished[job - 1].load(std::memory_order_acquire)))
        {
            order_broken = true;
        }
        ++runs[job];
        finished[job].store(true, std::memory_order_release);
    }

    void check_order() const
    {
        HPX_TEST(!order_broken);
        for (std::size_t j = 0; j != std::size_t(graph.rows) * graph.columns;
            ++j)
        {
            HPX_TEST_EQ(runs[j].load(), 1);
        }
    }

    grid_graph const& graph;
    std::unique_ptr<std::atomic<int>[]> runs;
    std::unique_ptr<std::atomic<bool>[]> finished;
    std::atomic<bool> order_broken{false};
};

template <typename Executor>
void test_grid(Executor&& exec)
{
    namespace ex = hpx::parallel::execution;

    for (grid_graph const g :
        {grid_graph{0, 0}, grid_graph{1, 1}, grid_graph{1, 100},
            grid_graph{100, 1}, grid_graph{30, 40}, grid_graph{100, 100}})
    {
        {
            grid_record record(g);
            ex::bulk_sync_execute_dependent(
                exec,
                [&record](
                    size_type job, int offset) { record.run(job, offset); },
                g, 42);
            record.check_order();
        }

        {
            grid_record record(g);
            auto f = ex::bulk_async_execute_dependent(
                exec,
                [&record](
                    size_type job, int offset) { record.run(job, offset); },
                g, 42);
            f.get();
            record.check_order();
        }
    }

    // a job that throws is reported, and the operation completes
    grid_graph const g{30, 40};
    auto f = [](size_type job) {
        if (job == 600)
        {
            throw std::runtime_error("job failed");
        }
    };

    bool caught = false;
    try
    {
        ex::bulk_sync_execute_dependent(exec, f, g);
    }
    catch (std::exception const&)
    {
        caught = true;
    }
    HPX_TEST(caught);

    caught = false;
    try
    {
        ex::bulk_async_execute_dependent(exec, f, g).get();
    }
    catch (std::exception const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
}

template <typename Executor>
void test_executor(Executor&& exec, std::string const& name)
{
    std::cout << name << std::endl;

    // an empty graph runs nothing
    dependency_graph empty;
    empty.finish();
    test_graph(exec, empty);

    // a single job
    dependency_graph one;
    one.add_node(1, {});
    one.finish();
    test_graph(exec, one);

    // a chain, and nodes that all wait for one node
    dependency_graph chain;
    dependency_graph fan;
    fan.add_node(1, {});
    for (size_type t = 0; t != 100; ++t)
    {
        if (t == 0)
        {
            chain.add_node(2, {});
        }
        else
        {
            chain.add_node(2, {t - 1});
        }
        fan.add_node(3, {0});
    }
    chain.finish();
    fan.finish();
    test_graph(exec, chain);
    test_graph(exec, fan);

    // A ready suffix follows blocked entries in the same worker block.
    // Exhausting the suffix must not hide a blocked entry when it is released.
    for (size_type const blockers : {size_type(1), size_type(8)})
    {
        dependency_graph blocked_prefix;
        blocked_prefix.add_node(1, {});    // delayed predecessor
        blocked_prefix.add_node(1, {});    // predecessor of the ready suffix
        for (size_type i = 0; i != blockers; ++i)
        {
            blocked_prefix.add_node(i % 2 + 1, {0, 1});
        }
        for (size_type i = 0; i != 128; ++i)
        {
            blocked_prefix.add_node(i % 3 + 1, {1});
        }
        blocked_prefix.finish();
        test_graph(exec, blocked_prefix);
        test_exception(exec, blocked_prefix);
    }

    // Each level has a job for every core, so every core owns one entry of
    // each of them. The suspending fork-join executors use ready masks from
    // three entries per core on. With and without a last job that waits for
    // all of them.
    auto const wide = static_cast<size_type>(2 * hpx::get_num_worker_threads());
    for (size_type const levels : {1, 2, 3, 4})
    {
        for (bool const last_job : {false, true})
        {
            dependency_graph g;
            size_type previous = g.add_node(wide, {});
            for (size_type level = 1; level != levels; ++level)
            {
                previous = g.add_node(wide, {previous});
            }
            if (last_job)
            {
                g.add_node(1, {previous});
            }
            g.finish();
            test_graph(exec, g);
            test_exception(exec, g);
        }
    }

    // Many levels that have a node with a job for every core each, more of
    // them than bits in a word: alone, and next to a node with a single job.
    // Each node waits for all nodes of the level before.
    for (bool const small_nodes : {false, true})
    {
        dependency_graph g;
        std::vector<size_type> previous;
        for (size_type level = 0; level != 150; ++level)
        {
            std::vector<size_type> nodes;
            if (small_nodes)
            {
                nodes.push_back(g.add_node(1, previous));
            }
            // every tenth level has none if there is another node
            if (!small_nodes || level % 10 != 9)
            {
                nodes.push_back(g.add_node(wide, previous));
            }
            previous = std::move(nodes);
        }
        g.finish();
        test_graph(exec, g);
        test_exception(exec, g);
    }

    dependency_graph all_ready;
    for (size_type i = 0; i != 128; ++i)
    {
        all_ready.add_node(i % 3 + 1, {});
    }
    all_ready.finish();
    test_graph(exec, all_ready);

    for (unsigned int i = 0; i != 5; ++i)
    {
        dependency_graph const g = make_graph(500, seed + i);
        test_graph(exec, g);
        test_exception(exec, g);
    }

    test_grid(exec);
}

// An executor with its own dependent operations: counts their calls and runs
// the jobs in the order of their numbers, which respects the graph.
struct dependent_executor
{
    template <typename F, typename... Ts>
    void bulk_sync_execute_dependent(
        F&& f, dependency_graph const& g, Ts&&... ts) const
    {
        ++*calls;
        for (size_type j = 0; j != g.jobs(); ++j)
        {
            f(j, ts...);
        }
    }

    template <typename F, typename... Ts>
    hpx::future<void> bulk_async_execute_dependent(
        F&& f, dependency_graph const& g, Ts&&... ts) const
    {
        bulk_sync_execute_dependent(std::forward<F>(f), g, ts...);
        return hpx::make_ready_future();
    }

    bool operator==(dependent_executor const& rhs) const noexcept
    {
        return calls == rhs.calls;
    }

    std::atomic<int>* calls;
};

namespace hpx::execution::experimental {

    template <>
    struct is_two_way_executor<dependent_executor> : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

// A function for the checks of the executors' operations.
struct no_op
{
    void operator()(std::uint32_t) const {}
};

// parallel_executor runs dependency graphs itself, not level by level
// through the fallback.
static_assert(requires(
    hpx::execution::parallel_executor const& exec, dependency_graph const& g) {
    exec.bulk_sync_execute_dependent(no_op{}, g);
    exec.bulk_async_execute_dependent(no_op{}, g);
});

// So do the suspending fork-join executors, in one region.
static_assert(requires(
    hpx::execution::experimental::suspending_fork_join_executor const& exec,
    dependency_graph const& g) {
    exec.bulk_sync_execute_dependent(no_op{}, g);
    exec.bulk_async_execute_dependent(no_op{}, g);
});
static_assert(requires(
    hpx::execution::experimental::shared_suspending_fork_join_executor const&
        exec,
    dependency_graph const& g) {
    exec.bulk_sync_execute_dependent(no_op{}, g);
    exec.bulk_async_execute_dependent(no_op{}, g);
});

// An executor's operations are used only for the graph types they take: the
// grid runs through the fallback.
static_assert(
    hpx::parallel::execution::detail::has_bulk_sync_execute_dependent_member<
        dependent_executor const&, no_op, dependency_graph>);
static_assert(
    !hpx::parallel::execution::detail::has_bulk_sync_execute_dependent_member<
        dependent_executor const&, no_op, grid_graph>);
static_assert(
    !hpx::parallel::execution::detail::has_bulk_sync_execute_dependent_member<
        hpx::execution::parallel_executor const&, no_op, grid_graph>);

// The customization points use the executor's own operations, also through
// a wrapper.
void test_forwarding()
{
    std::cout << "forwarding" << std::endl;

    dependency_graph const g = make_graph(100, seed);
    std::atomic<int> calls{0};

    dependent_executor const exec{&calls};
    test_graph(exec, g);
    HPX_TEST_EQ(calls.load(), 2);

    hpx::execution::experimental::annotating_executor const annotated(
        exec, "dependent");
    test_graph(annotated, g);
    HPX_TEST_EQ(calls.load(), 4);
}

// Root nodes with fewer jobs than there are workers: their jobs run at the
// same time, not one after the other on the worker that owns the node. Each
// root job waits until all root jobs have started (for at most 10 seconds,
// so that a serial run fails instead of hanging). Needs three cores or more:
// a node of two jobs on two workers is split anyway.
template <typename Executor>
void test_small_nodes(Executor const& exec, std::string const& name)
{
    auto const cores = static_cast<size_type>(hpx::get_num_worker_threads());
    if (cores < 3)
    {
        return;
    }
    std::cout << name << ", small nodes" << std::endl;

    auto run = [&](dependency_graph const& g, size_type const root_jobs) {
        std::atomic<size_type> started{0};
        std::atomic<bool> timed_out{false};
        std::atomic<std::size_t> combined{0};
        hpx::parallel::execution::bulk_sync_execute_dependent(
            exec,
            [&](size_type const job) {
                if (job >= root_jobs)
                {
                    ++combined;
                    return;
                }
                ++started;
                auto const deadline =
                    std::chrono::steady_clock::now() + std::chrono::seconds(10);
                // a wait, not a loop over data: no algorithm fits
                while (started.load() != root_jobs)
                {
                    if (std::chrono::steady_clock::now() > deadline)
                    {
                        timed_out = true;
                        return;
                    }
                    hpx::execution_base::this_thread::yield();
                }
            },
            g);
        HPX_TEST(!timed_out.load());
        HPX_TEST_EQ(combined.load(), std::size_t(1));
    };

    // a root of one job fewer than the cores, and a node that waits for it
    // (the jobs of the graph outnumber the cores, those of its widest level
    // don't)
    {
        dependency_graph g;
        size_type const root = g.add_node(cores - 1, {});
        g.add_node(1, {root});
        g.finish();
        run(g, cores - 1);
    }

    // two roots of half the cores each, and a node that waits for both
    if (cores >= 4)
    {
        dependency_graph g;
        size_type const first = g.add_node(cores / 2, {});
        size_type const second = g.add_node(cores - cores / 2, {});
        g.add_node(1, {first, second});
        g.finish();
        run(g, cores);
    }
}

// A graph narrower than the executor's cores, on an executor whose cores
// wrap around at the end of the pool, called from each worker thread: the
// workers limited to the width of the graph must be the ones that run its
// jobs (the caller's among them or not).
void test_wrapped_cores()
{
    auto const cores = static_cast<size_type>(hpx::get_num_worker_threads());
    if (cores < 3)
    {
        return;
    }
    std::cout << "parallel_executor, wrapped cores" << std::endl;

    namespace ex = hpx::execution::experimental;

    // a parameter sweep: the caller's worker thread, the first core, the
    // width of the graph
    for (size_type caller = 0; caller != cores; ++caller)
    {
        hpx::execution::parallel_executor const caller_exec(
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(caller)));

        hpx::async(caller_exec, [&] {
            for (size_type first_core = 1; first_core != cores; ++first_core)
            {
                auto const exec =
                    ex::with_first_core(hpx::execution::parallel_executor(),
                        static_cast<std::size_t>(first_core));
                for (size_type width = 2; width != cores; ++width)
                {
                    // two levels of width jobs and one of one job: more
                    // jobs than cores, but narrower
                    dependency_graph g;
                    size_type const first = g.add_node(width, {});
                    size_type const second = g.add_node(width, {first});
                    g.add_node(1, {second});
                    g.finish();

                    std::vector<std::atomic<int>> calls(2 * width + 1);
                    hpx::parallel::execution::bulk_sync_execute_dependent(
                        exec, [&](size_type const job) { ++calls[job]; }, g);
                    HPX_TEST(std::ranges::all_of(calls,
                        [](std::atomic<int> const& c) { return c == 1; }));
                }
            }
        }).get();
    }
}

// The jobs must not be combined: each gets a task of its own, and its own
// copies of the arguments.
template <typename Executor>
void test_independent(Executor const& exec, std::string const& name)
{
    std::cout << name << std::endl;

    namespace ex = hpx::execution::experimental;
    hpx::threads::thread_schedule_hint hint = ex::get_hint(exec);
    hint.sharing_mode(hpx::threads::thread_sharing_hint::do_not_combine_tasks);
    auto const independent = ex::with_hint(exec, hint);

    dependency_graph const g = make_graph(100, seed);
    test_graph(independent, g);
    test_exception(independent, g);

    int argument = 42;
    std::atomic<std::size_t> changed{0};
    hpx::parallel::execution::bulk_sync_execute_dependent(
        independent,
        [&](size_type, int& arg) {
            if (++arg != 43)
            {
                ++changed;
            }
        },
        g, argument);
    HPX_TEST_EQ(argument, 42);
    HPX_TEST_EQ(changed.load(), std::size_t(0));
}

// Jobs of late nodes wait for each other, after steps that take longer than
// the threads of the executor spin: the threads that wait for these nodes have
// suspended, and as many of them as there are jobs have to be woken. In a chain
// each node waits for the one before it.
template <typename Executor>
void test_long_steps(
    Executor const& exec, std::string const& name, bool const chain)
{
    auto const cores = static_cast<size_type>(hpx::get_num_worker_threads());
    if (cores < 3)
    {
        return;
    }
    std::cout << name << (chain ? ", chain of" : ",") << " long steps"
              << std::endl;

    // Each round: a long job, then nodes whose jobs together keep all but one
    // core busy: in one node, in one node for each core, or in a node of one
    // job and one of the others. A chain has only the first kind.
    dependency_graph g;
    std::vector<size_type> last_round;
    std::vector<size_type> meeting_of;
    size_type meetings = 0;
    constexpr size_type long_job = static_cast<size_type>(-1);
    for (int round = 0; round != 12; ++round)
    {
        size_type const root = g.add_node(1, last_round);
        meeting_of.push_back(long_job);
        last_round.clear();
        if (chain || round % 3 == 0)
        {
            last_round.push_back(g.add_node(cores - 1, {root}));
        }
        else if (round % 3 == 1)
        {
            std::generate_n(std::back_inserter(last_round), cores - 1,
                [&] { return g.add_node(1, {root}); });
        }
        else
        {
            last_round.push_back(g.add_node(1, {root}));
            last_round.push_back(g.add_node(cores - 2, {root}));
        }
        meeting_of.resize(meeting_of.size() + cores - 1, meetings);
        ++meetings;
    }
    g.finish();
    HPX_TEST_EQ(meeting_of.size(), std::size_t(g.jobs()));

    std::vector<std::atomic<size_type>> arrived(meetings);
    std::vector<std::atomic<int>> runs(g.jobs());
    std::atomic<bool> timed_out{false};
    hpx::parallel::execution::bulk_sync_execute_dependent(
        exec,
        [&](size_type const job) {
            ++runs[job];
            auto const now = std::chrono::steady_clock::now();
            if (meeting_of[job] == long_job)
            {
                auto const end = now + std::chrono::microseconds(300);
                // a wait, not a loop over data: no algorithm fits
                while (std::chrono::steady_clock::now() < end)
                {
                }
                return;
            }

            auto& count = arrived[meeting_of[job]];
            ++count;
            auto const deadline = now + std::chrono::seconds(10);
            while (count.load() != cores - 1 && !timed_out)
            {
                if (std::chrono::steady_clock::now() > deadline)
                {
                    timed_out = true;
                }
                hpx::execution_base::this_thread::yield();
            }
        },
        g);
    HPX_TEST(!timed_out.load());
    HPX_TEST(std::ranges::all_of(
        runs, [](std::atomic<int> const& n) { return n.load() == 1; }));
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
    {
        seed = vm["seed"].as<unsigned int>();
    }
    std::cout << "Using seed: " << seed << std::endl;

    test_executor(hpx::execution::parallel_executor(), "parallel_executor");
    test_late_blocker(hpx::execution::parallel_executor());
    // one core: the jobs run level by level on the calling thread
    test_executor(hpx::execution::experimental::with_processing_units_count(
                      hpx::execution::parallel_executor(), 1),
        "parallel_executor on one core");
    test_executor(hpx::execution::sequenced_executor(), "sequenced_executor");
    // Not fork_join_executor for now: it runs a single task as a region,
    // so the bulk calls of the asynchronous fallback, which runs in
    // async_execute, would be nested regions.
    test_executor(hpx::execution::experimental::suspending_fork_join_executor(),
        "suspending_fork_join_executor");
    test_late_blocker(
        hpx::execution::experimental::suspending_fork_join_executor());
    test_executor(
        hpx::execution::experimental::shared_suspending_fork_join_executor(),
        "shared_suspending_fork_join_executor");
    test_late_blocker(
        hpx::execution::experimental::shared_suspending_fork_join_executor());
    test_independent(
        hpx::execution::experimental::suspending_fork_join_executor(),
        "suspending_fork_join_executor, independent jobs");
    test_independent(
        hpx::execution::experimental::shared_suspending_fork_join_executor(),
        "shared_suspending_fork_join_executor, independent jobs");
    test_small_nodes(hpx::execution::parallel_executor(), "parallel_executor");
    test_small_nodes(
        hpx::execution::experimental::shared_suspending_fork_join_executor(),
        "shared_suspending_fork_join_executor");
    {
        namespace ex = hpx::execution::experimental;
        for (bool const chain : {false, true})
        {
            test_long_steps(ex::suspending_fork_join_executor(),
                "suspending_fork_join_executor", chain);
            test_long_steps(ex::shared_suspending_fork_join_executor(),
                "shared_suspending_fork_join_executor", chain);
            // the threads suspend at once
            test_long_steps(
                ex::suspending_fork_join_executor(
                    hpx::threads::thread_priority::bound,
                    hpx::threads::thread_stacksize::small_,
                    ex::suspending_fork_join_executor::loop_schedule::static_,
                    std::chrono::nanoseconds(0)),
                "suspending_fork_join_executor without spinning", chain);
        }
    }
    test_wrapped_cores();
    test_forwarding();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc_cmdline(
        "usage: " HPX_APPLICATION_STRING " [options]");
    desc_cmdline.add_options()("seed,s",
        hpx::program_options::value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_cmdline;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
