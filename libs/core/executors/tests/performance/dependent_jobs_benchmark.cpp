//  Copyright (c) 2026 Ayush
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Scheduling costs for several dependency-graph shapes. Graph construction
// and result checking are outside the timed region.
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/program_options.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

using graph_type = hpx::execution::experimental::dependency_graph;
using size_type = graph_type::size_type;

int hpx_main(hpx::program_options::variables_map& vm)
{
    auto n = vm["count"].as<unsigned>();
    auto mode = vm["mode"].as<std::string>();
    auto executor_name = vm["executor"].as<std::string>();
    auto iterations = vm["iterations"].as<unsigned>();
    auto warmup = vm["warmup"].as<unsigned>();
    if (n == 0 || n > 4096)
    {
        std::cerr << "count must be in 1..4096\n";
        hpx::local::finalize();
        return 1;
    }

    bool const held_root = mode == "blocked" || mode == "distributed";
    if (!held_root && mode != "all_ready" && mode != "chain" &&
        mode != "fan_out")
    {
        std::cerr << "unknown mode\n";
        hpx::local::finalize();
        return 1;
    }
    if (executor_name != "parallel" && executor_name != "suspending_fork_join")
    {
        std::cerr << "unknown executor\n";
        hpx::local::finalize();
        return 1;
    }
    if (held_root && hpx::get_num_worker_threads() < 2)
    {
        std::cerr
            << "blocked and distributed modes require at least two workers\n";
        hpx::local::finalize();
        return 1;
    }

    auto const graph_begin = std::chrono::steady_clock::now();
    graph_type graph;
    graph.reserve(2 * n + 3, 3 * n + 2);
    if (held_root)
    {
        graph.add_node(1, {});    // slow root on worker 0
        graph.add_node(1, {});    // fast root on worker 1
        if (mode == "blocked")
            graph.add_node(1, {1, 0});
        for (unsigned i = 0; i != n; ++i)
        {
            if (mode == "distributed")
                graph.add_node(1, {1, 0});
            graph.add_node(1, {1});
        }
    }
    else
    {
        for (unsigned i = 0; i != n; ++i)
        {
            if (mode == "all_ready" || i == 0)
                graph.add_node(1, {});
            else if (mode == "chain")
                graph.add_node(1, {i - 1});
            else
                graph.add_node(1, {0});
        }
    }
    graph.finish();
    auto const graph_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - graph_begin)
                              .count();
    std::cout << "construction," << executor_name << ',' << mode << ',' << n
              << ',' << graph.nodes() << ',' << graph.jobs() << ',' << graph_ns
              << '\n';

    auto runs = std::make_unique<std::atomic<unsigned>[]>(graph.jobs());
    auto completed = std::make_unique<std::atomic<bool>[]>(graph.jobs());
    for (size_type j = 0; j != graph.jobs(); ++j)
    {
        runs[j].store(0);
        completed[j].store(false);
    }
    std::atomic<bool> slow_started{false}, slow_finished{false};
    std::atomic<unsigned> ready_done{0};
    std::atomic<bool> bad_order{false};
    std::atomic<bool> timed_out{false};

    hpx::execution::parallel_executor const parallel_exec;
    hpx::execution::experimental::suspending_fork_join_executor const
        suspending_exec;

    auto body = [&](size_type job) {
        for (size_type predecessor : graph.predecessors(graph.node_of(job)))
        {
            for (size_type j = graph.first_job(predecessor);
                j != graph.last_job(predecessor); ++j)
            {
                if (!completed[j].load(std::memory_order_acquire))
                    bad_order.store(true);
            }
        }
        if (held_root && job == 0)
        {
            slow_started.store(true, std::memory_order_release);
            auto const deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (ready_done.load(std::memory_order_acquire) != n)
            {
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    timed_out.store(true);
                    break;
                }
                std::this_thread::yield();
            }
            slow_finished.store(true, std::memory_order_release);
        }
        else if (held_root && job == 1)
        {
            auto const deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!slow_started.load(std::memory_order_acquire))
            {
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    timed_out.store(true);
                    break;
                }
                std::this_thread::yield();
            }
        }
        else if (held_root &&
            ((mode == "blocked" && job >= 3) ||
                (mode == "distributed" && job >= 3 && job % 2 == 1)))
        {
            ready_done.fetch_add(1, std::memory_order_acq_rel);
        }
        runs[job].fetch_add(1);
        completed[job].store(true, std::memory_order_release);
    };

    std::uint64_t const total_iterations = std::uint64_t(warmup) + iterations;
    for (std::uint64_t iteration = 0; iteration != total_iterations;
        ++iteration)
    {
        for (size_type j = 0; j != graph.jobs(); ++j)
        {
            runs[j].store(0);
            completed[j].store(false);
        }
        slow_started.store(false);
        slow_finished.store(false);
        ready_done.store(0);
        bad_order.store(false);
        timed_out.store(false);

        auto begin = std::chrono::steady_clock::now();
        if (executor_name == "parallel")
        {
            hpx::parallel::execution::bulk_async_execute_dependent(
                parallel_exec, body, graph)
                .get();
        }
        else
        {
            hpx::parallel::execution::bulk_async_execute_dependent(
                suspending_exec, body, graph)
                .get();
        }
        auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - begin)
                           .count();

        bool ok = !bad_order.load() && !timed_out.load() &&
            (!held_root || (slow_finished.load() && ready_done.load() == n));
        for (size_type j = 0; j != graph.jobs(); ++j)
            ok &= runs[j].load() == 1;
        if (!ok)
        {
            std::cerr << "dependency or exactly-once assertion failed\n";
            throw std::runtime_error("dependent jobs benchmark failed");
        }
        if (iteration >= warmup)
        {
            std::cout << executor_name << ',' << mode << ',' << n << ','
                      << graph.nodes() << ',' << graph.jobs() << ','
                      << iteration - warmup << ',' << elapsed << '\n';
        }
    }
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc("Dependent-jobs benchmark");
    desc.add_options()("count",
        hpx::program_options::value<unsigned>()->default_value(64),
        "number of ready jobs")("mode",
        hpx::program_options::value<std::string>()->default_value("blocked"),
        "graph mode")("executor",
        hpx::program_options::value<std::string>()->default_value("parallel"),
        "parallel or suspending_fork_join")("iterations",
        hpx::program_options::value<unsigned>()->default_value(20),
        "measured iterations")("warmup",
        hpx::program_options::value<unsigned>()->default_value(2),
        "warmup iterations");
    hpx::local::init_params args;
    args.desc_cmdline = desc;
    return hpx::local::init(hpx_main, argc, argv, args);
}
