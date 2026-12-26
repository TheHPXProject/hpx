//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A smoke test of hpx_tune's chunk area: run the tool as a process of its
// own, for a small pool and few regions, and check what it wrote. The file
// has to hold a section per executor with the values of the pool size
// measured, and no section for that pool size, which would only repeat
// them; parallel_executor keeps HPX's default and gets no minimal chunk time.
// The HPX runtime started with it (--hpx:config) has to give each executor
// that minimal chunk time and cost of a continuation (get_chunking_costs).
// Loops chunked by
// task_size_chunk_size, attached to
// the policy so that it doesn't depend on HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS,
// with a body that has a task size, have to get their cores and chunks from
// these values: without both, the values have no effect. The report has to
// hold the chunk area's measurements. A rule the tool doesn't know makes it
// fail without writing a file. hpx_tune --check has to hold for the file
// the tool wrote and fail for one whose value the runtime doesn't take.
// The test checks the form of the files and that HPX takes their values,
// not whether the values are good for the machine.
//
// HPX_TUNE_EXECUTABLE and HPX_TUNE_TEST_DIRECTORY are set by CMake.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace ex = hpx::execution::experimental;

namespace {

    std::string const chunk_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_chunk.ini";
    std::string const report_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_chunk.json";
    std::string const check_report_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_chunk_check.json";
    std::string const wrong_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_chunk_wrong.ini";
    std::string const refused_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_chunk_refused.ini";

    // the pool size the tool measures; the runtime of this test may have
    // another, as the tool also writes the value for the sizes not measured
    constexpr std::size_t pool_size = 2;

    // the given text in double quotes, as one argument of a command
    std::string quote_text(std::string const& text)
    {
        return '"' + text + '"';
    }

    // run hpx_tune with the given arguments, return its exit code
    int run_tool(std::string const& arguments)
    {
        std::string command = hpx::util::format(
            "{} {}", quote_text(HPX_TUNE_EXECUTABLE), arguments);
#if defined(_WIN32)
        // cmd.exe drops the first and the last quote of a command that
        // starts with one
        command = quote_text(command);
#endif
        hpx::util::format_to(std::cout, "running: {}\n", command) << std::flush;
        return std::system(command.c_str());
    }

    std::string read_file(std::string const& name)
    {
        std::ifstream in(name);
        return std::string(std::istreambuf_iterator<char>(in),
            std::istreambuf_iterator<char>());
    }

    std::vector<std::string> const executors = {
        "parallel", "fork_join", "suspending_fork_join"};

    // the cost of a continuation the report fitted for an executor, in
    // microseconds, if it has the executor's row
    std::optional<double> reported_continuation_us(
        std::string const& json, std::string const& executor)
    {
        std::string const row = R"({"executor": ")" + executor +
            R"(", "pool_size": )" + std::to_string(pool_size) +
            R"(, "chain_us": )";
        std::string const member = R"("continuation_us": )";
        std::size_t const at =
            json.find(row, json.find(R"("continuation_costs": [)"));
        std::size_t const value =
            at == std::string::npos ? at : json.find(member, at);
        if (value == std::string::npos)
        {
            return std::nullopt;
        }
        return std::stod(json.substr(value + member.size()));
    }

    std::string key(std::string const& executor, std::string const& size)
    {
        if (size.empty())
        {
            return hpx::util::format(
                "hpx.task_size_chunk_size.{}.min_chunk_time_us", executor);
        }
        return hpx::util::format(
            "hpx.task_size_chunk_size.{}.{}.min_chunk_time_us", executor, size);
    }

    // the file, read with HPX's ini reader: each executor's section with a
    // positive value, except parallel_executor's, which keeps HPX's
    // default; no section of the pool size, whose values are those of the
    // executor's (a more specific section holds only what differs)
    void check_file()
    {
        hpx::util::section file;
        file.read(chunk_file);
        std::string const json = read_file(report_file);
        std::string const size = std::to_string(pool_size);
        for (std::string const& executor : executors)
        {
            std::string const value = file.get_entry(key(executor, ""), "");
            if (executor == "parallel")
            {
                HPX_TEST_MSG(value.empty(), key(executor, "").c_str());
            }
            else
            {
                HPX_TEST_MSG(!value.empty(), key(executor, "").c_str());
                HPX_TEST_MSG(value.empty() || std::stod(value) > 0.0,
                    key(executor, "").c_str());
            }

            // every executor gets the cost of a continuation the report
            // fitted for it, if the runtime takes it (1 ns to 1 ms; a noisy
            // fit can be negative)
            std::string const continuation = hpx::util::format(
                "hpx.task_size_chunk_size.{}.continuation_cost_ns", executor);
            std::string const cost = file.get_entry(continuation, "");
            std::optional<double> const fitted =
                reported_continuation_us(json, executor);
            HPX_TEST_MSG(fitted.has_value(), continuation.c_str());
            double const fitted_ns = fitted ? 1000.0 * *fitted : 0.0;
            if (fitted_ns >= 1.0 && fitted_ns <= 1e6)
            {
                HPX_TEST_MSG(!cost.empty() && std::stod(cost) > 0.0,
                    continuation.c_str());
            }
            else
            {
                HPX_TEST_MSG(cost.empty(), continuation.c_str());
            }

            for (char const* const entry : {"min_chunk_time_us",
                     "start_cost_ns", "core_cost_ns", "continuation_cost_ns"})
            {
                std::string const sized = hpx::util::format(
                    "hpx.task_size_chunk_size.{}.{}.{}", executor, size, entry);
                HPX_TEST_MSG(!file.has_entry(sized), sized.c_str());
            }
        }
    }

    // the report: the chunk area's part, with the options it ran with
    void check_report()
    {
        std::string const json = read_file(report_file);
        for (char const* member : {R"("areas": {"chunk": {)",
                 R"("pool_sizes": [2])", R"("regions": 50)", R"("runs": 1)",
                 R"("rule": "fitted")", R"("chunks_per_core": )",
                 R"("measured_region_times": [{"run": 0, )",
                 R"("region_times": [{"executor": "parallel", )",
                 R"("costs": [{"executor": "parallel", )",
                 R"("chain_times": [{"executor": "parallel", )",
                 R"("continuation_costs": [{"executor": "parallel", )",
                 R"("settings": [{"key": "hpx.task_size_chunk_size.)"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
    }

    // the value the file gives an executor of this runtime, as the runtime
    // reads it: its pool size's, else the executor's, else HPX's default
    std::chrono::nanoseconds expected(std::string const& executor)
    {
        std::string const size = std::to_string(hpx::get_num_worker_threads());
        std::string value = hpx::get_config_entry(key(executor, size), "");
        if (value.empty())
            value = hpx::get_config_entry(key(executor, ""), "");
        if (value.empty())
            return ex::detail::get_task_size_chunk_size_defaults()
                .min_chunk_time;
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::duration<double, std::micro>(std::stod(value)));
    }

    // the cost of a continuation the file gives an executor of this runtime:
    // its pool size's, else the executor's, else HPX's default
    std::chrono::nanoseconds expected_continuation(std::string const& executor)
    {
        std::string const prefix = "hpx.task_size_chunk_size." + executor;
        std::string const size = std::to_string(hpx::get_num_worker_threads());
        std::string value = hpx::get_config_entry(
            hpx::util::format("{}.{}.continuation_cost_ns", prefix, size), "");
        if (value.empty())
            value = hpx::get_config_entry(prefix + ".continuation_cost_ns", "");
        if (value.empty())
            return ex::detail::get_default_continuation_cost(executor);
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::duration<double, std::nano>(std::stod(value)));
    }

    // task_size_chunk_size on a loop of the executor, with a body of nano
    // task size (1 ns per iteration): the cores and the chunks follow from
    // the executor's value, and a loop with it attached runs every iteration
    template <typename Executor>
    void check_task_size_control(
        Executor const& exec, std::string const& executor)
    {
        std::chrono::nanoseconds const value = expected(executor);
        HPX_TEST_MSG(ex::get_chunking_costs(exec).min_chunk_time == value,
            executor.c_str());
        HPX_TEST_MSG(ex::get_chunking_costs(exec).continuation_cost ==
                expected_continuation(executor),
            executor.c_str());

        ex::task_size_chunk_size const tscs;
        auto const body = hpx::nano_task([](std::size_t) {});
        auto const iteration = tscs.measure_iteration(exec, body, 1);
        HPX_TEST_MSG(
            iteration.value() == std::chrono::nanoseconds(1), executor.c_str());

        // the iterations of one core: chunks_per_core chunks of the value
        std::size_t const chunks_per_core =
            ex::detail::get_task_size_chunk_size_defaults().chunks_per_core;
        auto const per_core =
            static_cast<std::size_t>(value.count()) * chunks_per_core;
        std::size_t const available = ex::processing_units_count(exec);

        // the loops every rule of task_size_chunk_size agrees on (the rule
        // itself is checked by task_size_chunk_size_configuration): a loop of
        // one iteration stays on one core, and one of four times the work
        // all cores need to break even, by any of the costs, takes them all
        HPX_TEST_EQ_MSG(tscs.processing_units_count(exec, iteration, 1),
            std::size_t(1), executor.c_str());
        auto const costs = ex::get_chunking_costs(exec);
        auto const core = static_cast<std::size_t>(costs.core_cost.count());
        auto const start = static_cast<std::size_t>(costs.start_cost.count());
        // (in double, as it wraps in std::size_t on 32-bit builds for large
        // costs; a bound std::size_t can't hold isn't checked)
        auto const d = [](std::size_t const v) {
            return static_cast<double>(v);
        };
        double const huge = 4.0 *
            (std::max) ({d(available) * d(available) * d(core),
                d(available) * d(start), d(available) * d(per_core),
                1000000.0});
        // with a table of the cores by work, its last cores (at most the
        // available ones) take the place of all of them
        std::size_t expected_huge = available;
        if (costs.cores_by_work != nullptr && !costs.cores_by_work->empty())
        {
            expected_huge =
                (std::min) (costs.cores_by_work->back().cores, available);
        }
        if (huge < d((std::numeric_limits<std::size_t>::max)()))
        {
            HPX_TEST_EQ_MSG(tscs.processing_units_count(exec, iteration,
                                static_cast<std::size_t>(huge)),
                expected_huge, executor.c_str());
        }

        // on two cores, a loop of one core's work has chunks of the value
        HPX_TEST_EQ_MSG(tscs.get_chunk_size(exec, iteration, 2, per_core),
            static_cast<std::size_t>(value.count()), executor.c_str());

        // a loop with task_size_chunk_size attached, for some cores
        std::size_t const count = 3 * per_core + 7;
        std::vector<std::atomic<int>> calls(count);
        hpx::experimental::for_loop(hpx::execution::par.on(exec).with(tscs),
            std::size_t(0), count, hpx::nano_task([&](std::size_t const i) {
                calls[i].fetch_add(1, std::memory_order_relaxed);
            }));
        std::size_t wrong = 0;
        for (auto const& c : calls)
        {
            wrong += c.load() != 1 ? 1 : 0;
        }
        HPX_TEST_EQ_MSG(wrong, std::size_t(0), executor.c_str());
    }

    // the runtime started with the file: each executor asks for its value,
    // and the task size control uses it
    int check_with_runtime()
    {
        check_task_size_control(
            hpx::execution::parallel_executor(), "parallel");
        {
            ex::fork_join_executor const exec;
            check_task_size_control(exec, "fork_join");
        }
        {
            ex::suspending_fork_join_executor const exec;
            check_task_size_control(exec, "suspending_fork_join");
        }
        // the shared executor reads the suspending executor's entries
        check_task_size_control(
            ex::shared_suspending_fork_join_executor(), "suspending_fork_join");
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    // the chunk area alone, small enough for a test
    std::string const options = hpx::util::format(
        "--chunk --chunk-pool-size {} --chunk-runs 1 --chunk-regions 50 "
        "--chunk-chains 5 --repeats 3",
        pool_size);
    HPX_TEST_EQ(run_tool(hpx::util::format("{} --output {} --report {}",
                    options, quote_text(chunk_file), quote_text(report_file))),
        0);
    check_file();
    check_report();

    // the report has the times of the shapes of loops the tables come from,
    // for both executors, and every loop has a work estimate (an algorithm
    // that gives its iterations no run time is left out of the tables)
    {
        std::string const json = read_file(report_file);
        for (char const* member :
            {R"("table_shape_times": [{)", R"("loops_without_work": [])",
                R"("executor": "parallel", "pool_size")",
                R"("executor": "suspending_fork_join", "pool_size")",
                R"("loop": "copy")", R"("placement": "cold")"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
    }

    // the file through the runtime: accepted with --hpx:config, and its
    // values reach the executors
    std::string const config = "--hpx:config=" + chunk_file;
    std::vector<char*> args(argv, argv + argc);
    args.push_back(const_cast<char*>(config.c_str()));
    args.push_back(nullptr);
    HPX_TEST_EQ(hpx::local::init(check_with_runtime,
                    static_cast<int>(args.size() - 1), args.data()),
        0);

    // the file checked (hpx_tune --check): its children, started with it,
    // read back the values it gives, so the check holds
    HPX_TEST_EQ(run_tool(hpx::util::format("--chunk --check {} --report {}",
                    quote_text(chunk_file), quote_text(check_report_file))),
        0);
    {
        std::string const json = read_file(check_report_file);
        for (char const* member :
            {R"("check": {"chunk": {"checked": true)", R"("failures": [])",
                R"("executor": "fork_join")", R"("holds": true)"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
    }

    // a file with a table of the cores by work: the runtime takes it, the
    // loops at its breakpoints get its cores, the check holds
    {
        std::ofstream out(wrong_file);
        hpx::util::format_to(out,
            "[hpx.task_size_chunk_size.parallel.{}]\n"
            "cores_by_work_us = 0.002:2,0.004:{}\n",
            pool_size, pool_size);
    }
    HPX_TEST_EQ(run_tool("--chunk --check " + quote_text(wrong_file)), 0);

    // breakpoints less than a nanosecond apart: the loops are probed at
    // whole nanoseconds, where the runtime gives the later breakpoint's
    // cores, the check holds
    {
        std::ofstream out(wrong_file);
        hpx::util::format_to(out,
            "[hpx.task_size_chunk_size.parallel.{}]\n"
            "cores_by_work_us = 0.0011:1,0.0012:2\n",
            pool_size);
    }
    HPX_TEST_EQ(run_tool("--chunk --check " + quote_text(wrong_file)), 0);

    // an empty table for the pool size: the runtime takes the executor's,
    // the check holds
    {
        std::ofstream out(wrong_file);
        hpx::util::format_to(out,
            "[hpx.task_size_chunk_size.parallel]\n"
            "cores_by_work_us = 0.002:2\n"
            "[hpx.task_size_chunk_size.parallel.{}]\n"
            "cores_by_work_us =\n",
            pool_size);
    }
    HPX_TEST_EQ(run_tool("--chunk --check " + quote_text(wrong_file)), 0);

    // a value that isn't a table (a work above a second): the runtime
    // ignores it, the check fails
    {
        std::ofstream out(wrong_file);
        hpx::util::format_to(out,
            "[hpx.task_size_chunk_size.parallel.{}]\n"
            "cores_by_work_us = 2000000:2\n",
            pool_size);
    }
    HPX_TEST_NEQ(run_tool("--chunk --check " + quote_text(wrong_file)), 0);

    // a file whose value the runtime doesn't take (above a second, out of
    // range): the executor keeps the default, the check fails
    {
        std::ofstream out(wrong_file);
        hpx::util::format_to(out,
            "[hpx.task_size_chunk_size.fork_join.{}]\n"
            "min_chunk_time_us = 2000000\n",
            pool_size);
    }
    HPX_TEST_NEQ(run_tool("--chunk --check " + quote_text(wrong_file)), 0);

    // the same for the cost of a continuation (above a millisecond): the
    // executor keeps the default, the check fails
    {
        std::ofstream out(wrong_file);
        hpx::util::format_to(out,
            "[hpx.task_size_chunk_size.fork_join.{}]\n"
            "continuation_cost_ns = 2000000\n",
            pool_size);
    }
    HPX_TEST_NEQ(run_tool("--chunk --check " + quote_text(wrong_file)), 0);

    // the same as the global value: the runtime keeps the defaults, the
    // check fails
    {
        std::ofstream out(wrong_file);
        out << "[hpx.task_size_chunk_size]\n"
            << "continuation_cost_ns = 2000000\n";
    }
    HPX_TEST_NEQ(run_tool("--chunk --check " + quote_text(wrong_file)), 0);

    // a rule the tool doesn't know: it fails and writes no file
    std::remove(refused_file.c_str());
    HPX_TEST_NEQ(
        run_tool(hpx::util::format("{} --chunk-rule no_such_rule --output {}",
            options, quote_text(refused_file))),
        0);
    HPX_TEST(!std::ifstream(refused_file).good());

    return hpx::util::report_errors();
}
