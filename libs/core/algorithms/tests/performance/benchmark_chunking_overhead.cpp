//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// What choosing the number of cores and the chunk size costs a parallel loop,
// compared to merging small inputs: times std::merge, hpx::merge with seq and
// with parallel policies (par and par with task_size_chunk_size, each with
// the default executor and with the suspending fork-join executor), and the
// steps of the chunking of the parallel merge on their own.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace {

    std::size_t repetitions = 20000;
    std::size_t batches = 21;

    std::uint64_t volatile sink = 0;

    // the median time of a call of f in nanoseconds, over batches of
    // repetitions calls each, after one batch that isn't timed
    template <typename F>
    double time_per_call(F&& f)
    {
        for (std::size_t i = 0; i != repetitions; ++i)
            f();

        std::vector<double> times;
        times.reserve(batches);
        for (std::size_t b = 0; b != batches; ++b)
        {
            auto const start = std::chrono::steady_clock::now();
            for (std::size_t i = 0; i != repetitions; ++i)
                f();
            auto const end = std::chrono::steady_clock::now();
            times.push_back(
                std::chrono::duration<double, std::nano>(end - start).count() /
                static_cast<double>(repetitions));
        }
        std::sort(times.begin(), times.end());
        return times[times.size() / 2];
    }

    void report(std::string const& name, double ns)
    {
        std::cout << name << ": " << ns << " ns\n";
    }

    using iterator = std::vector<int>::iterator;

    // the merge and the steps of its chunking with the given policy
    template <typename Policy>
    void measure(std::string const& name, Policy const& policy,
        std::vector<int> const& v1, std::vector<int> const& v2,
        std::vector<int>& dest)
    {
        std::size_t const size = v1.size();
        std::cout << "\n" << name << "\n";

        report("  hpx::merge", time_per_call([&] {
            hpx::merge(policy, v1.begin(), v1.end(), v2.begin(), v2.end(),
                dest.begin());
            sink = sink + static_cast<std::uint64_t>(dest[size]);
        }));

        // the loop body of the parallel merge, with the size merge gives it
        auto const chunk = [](std::size_t, std::size_t) {};
        auto const f = hpx::threads::detail::with_task_size(chunk,
            hpx::parallel::detail::task_size_of_iteration<Policy,
                hpx::parallel::detail::task_size_argument_t<iterator,
                    hpx::identity>,
                hpx::parallel::detail::task_size_argument_t<iterator,
                    hpx::identity>>(hpx::experimental::iteration_factors::merge,
                std::less<>(), v1.cbegin(),
                hpx::parallel::detail::writes(dest.begin())));

        std::size_t const count = 2 * size;
        hpx::util::counting_iterator<std::size_t> first(std::size_t(0));

        {
            auto p = policy;
            std::size_t cores = 0;
            auto shape =
                hpx::parallel::util::detail::get_bulk_iteration_shape_idx(
                    p, f, first, count, cores);
            std::size_t chunks = 0;
            for (auto it = shape.begin(); it != shape.end(); ++it)
                ++chunks;
            std::cout << "  chosen: cores " << cores << ", chunks " << chunks
                      << "\n";
        }

        report("  chunking (get_bulk_iteration_shape_idx)", time_per_call([&] {
            auto p = policy;
            std::size_t cores = 0;
            auto shape =
                hpx::parallel::util::detail::get_bulk_iteration_shape_idx(
                    p, f, first, count, cores);
            sink = sink + cores + static_cast<std::uint64_t>(shape.size());
        }));

        auto const exec = policy.executor();
        auto const params = policy.parameters();
        auto const no_test = [](std::size_t) -> std::size_t { return 0; };

        hpx::chrono::steady_duration const duration =
            hpx::execution::experimental::measure_iteration(params, exec,
                hpx::threads::detail::with_task_size_of(no_test, f), count);
        std::cout << "  iteration duration: "
                  << duration.as_picoseconds().count() << " ps\n";

        report("  measure_iteration", time_per_call([&] {
            auto const d =
                hpx::execution::experimental::measure_iteration(params, exec,
                    hpx::threads::detail::with_task_size_of(no_test, f), count);
            sink = sink + static_cast<std::uint64_t>(d.value().count());
        }));

        report("  processing_units_count (parameters)", time_per_call([&] {
            sink = sink +
                hpx::execution::experimental::processing_units_count(
                    params, exec, duration, count);
        }));

        report("  get_chunking_costs (executor)", time_per_call([&] {
            auto const costs =
                hpx::execution::experimental::get_chunking_costs(exec);
            sink =
                sink + static_cast<std::uint64_t>(costs.min_chunk_time.count());
        }));

        report("  get_chunk_size (parameters, 1 core)", time_per_call([&] {
            sink = sink +
                hpx::execution::experimental::get_chunk_size(
                    params, exec, duration, 1, count);
        }));
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    std::size_t const size = vm["size"].as<std::size_t>();
    repetitions = vm["repetitions"].as<std::size_t>();
    if (size == 0)
    {
        // the measurements read the merged element at index size
        std::cerr << "--size must be at least 1\n";
        hpx::local::finalize();
        return 1;
    }
    if (repetitions == 0)
    {
        // the times are divided by the number of repetitions
        std::cerr << "--repetitions must be at least 1\n";
        hpx::local::finalize();
        return 1;
    }

    std::vector<int> v1(size), v2(size), dest(2 * size);
    for (std::size_t i = 0; i != size; ++i)
    {
        v1[i] = static_cast<int>(2 * i);
        v2[i] = static_cast<int>(2 * i + 1);
    }

    std::cout << "threads: " << hpx::get_os_thread_count()
              << ", elements per input: " << size << "\n";

    report("std::merge", time_per_call([&] {
        std::merge(v1.begin(), v1.end(), v2.begin(), v2.end(), dest.begin());
        sink = sink + static_cast<std::uint64_t>(dest[size]);
    }));

    report("hpx::merge(seq)", time_per_call([&] {
        hpx::merge(hpx::execution::seq, v1.begin(), v1.end(), v2.begin(),
            v2.end(), dest.begin());
        sink = sink + static_cast<std::uint64_t>(dest[size]);
    }));

    namespace ex = hpx::execution::experimental;
    using hpx::execution::par;
    ex::task_size_chunk_size const tscs;

    measure("par", par, v1, v2, dest);
    measure("par.with(task_size_chunk_size)", par.with(tscs), v1, v2, dest);
    {
        ex::suspending_fork_join_executor const exec;
        measure("par.on(suspending_fork_join_executor)", par.on(exec), v1, v2,
            dest);
        measure("par.on(suspending_fork_join_executor)"
                ".with(task_size_chunk_size)",
            par.on(exec).with(tscs), v1, v2, dest);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("size", value<std::size_t>()->default_value(128),
        "the number of elements of each input")("repetitions",
        value<std::size_t>()->default_value(20000),
        "the number of calls per timed batch");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc;
    return hpx::local::init(hpx_main, argc, argv, init_args);
}
