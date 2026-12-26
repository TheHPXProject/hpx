//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/tuning/chunk_table.hpp>
#include <hpx/tuning/ini_file.hpp>
#include <hpx/tuning/tuned_setting.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace hpx::tuning::detail {

    // a given number of cores, with the chunk size task_size_chunk_size
    // gives a loop on that many cores: the shape an application runs when
    // the rule chooses those cores, so the table learns its cores for the
    // chunks the runtime makes (task_size_chunk_size's estimate of an
    // iteration, with the algorithm's iteration factor, and the executor's
    // minimal chunk time and chunks per core)
    struct table_cores_shape
    {
        using uses_task_size = std::true_type;

        template <typename Executor, typename F>
        hpx::chrono::steady_duration measure_iteration(
            Executor&& exec, F&& f, std::size_t const count) const
        {
            return tscs.measure_iteration(
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f), count);
        }

        template <typename Executor>
        std::size_t processing_units_count(
            Executor&&, hpx::chrono::steady_duration const&, std::size_t) const
        {
            return cores;
        }

        template <typename Executor>
        std::size_t get_chunk_size(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration, std::size_t,
            std::size_t const count) const
        {
            return tscs.get_chunk_size(
                HPX_FORWARD(Executor, exec), iteration_duration, cores, count);
        }

        hpx::execution::experimental::task_size_chunk_size tscs;
        std::size_t cores = 1;
    };

    // task_size_chunk_size, recording the run time of an iteration it
    // estimates (a plain pointer: an algorithm may copy the parameters into
    // each of its chunks)
    struct table_recording_chunk_size
    {
        using uses_task_size = std::true_type;

        template <typename Executor, typename F>
        hpx::chrono::steady_duration measure_iteration(
            Executor&& exec, F&& f, std::size_t const count) const
        {
            auto const time = tscs.measure_iteration(exec, f, count);
            *iteration_ps = time.as_picoseconds().count();
            return time;
        }

        template <typename Executor>
        std::size_t processing_units_count(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const count) const
        {
            return tscs.processing_units_count(exec, iteration_duration, count);
        }

        template <typename Executor>
        std::size_t get_chunk_size(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const cores, std::size_t const count) const
        {
            return tscs.get_chunk_size(exec, iteration_duration, cores, count);
        }

        hpx::execution::experimental::task_size_chunk_size tscs;
        std::int64_t* iteration_ps = nullptr;
    };
}    // namespace hpx::tuning::detail

template <>
struct hpx::execution::experimental::is_executor_parameters<
    hpx::tuning::detail::table_cores_shape> : std::true_type
{
};

template <>
struct hpx::execution::experimental::is_executor_parameters<
    hpx::tuning::detail::table_recording_chunk_size> : std::true_type
{
};

namespace hpx::tuning {

    std::vector<std::string> chunk_table_executors()
    {
        return {"parallel", "suspending_fork_join"};
    }

    std::vector<std::string> chunk_table_loops()
    {
        return {"copy", "find", "minmax_element", "unique", "merge"};
    }

    namespace {

        namespace ex = hpx::execution::experimental;

        // the data of the loops: the input a (and its values, to write it
        // again), the input b of two sorted halves (and its values), the
        // output c
        struct table_data
        {
            explicit table_data(std::size_t const n)
              : a(n)
              , b(n)
              , c(n)
            {
                std::mt19937_64 gen(42);
                std::uniform_real_distribution<double> dist(0.0, 1.0);
                for (double& x : a)
                    x = dist(gen);
                b = a;
                auto const half = static_cast<std::ptrdiff_t>(n / 2);
                std::sort(b.begin(), b.begin() + half);
                std::sort(b.begin() + half, b.end());
                values_a = a;
                values_b = b;
            }

            std::vector<double> a, b, c;
            std::vector<double> values_a, values_b;
        };

        void check_loop(std::string const& name)
        {
            std::vector<std::string> const loops = chunk_table_loops();
            if (std::find(loops.begin(), loops.end(), name) == loops.end())
            {
                throw std::invalid_argument(
                    "measure_table_times: unknown loop " + name);
            }
        }

        // runs the loop of the given name with the given policy
        template <typename Policy>
        void run_loop(
            std::string const& name, Policy const& policy, table_data& d)
        {
            if (name == "copy")
            {
                hpx::copy(policy, d.a.begin(), d.a.end(), d.c.begin());
            }
            else if (name == "find")
            {
                bool const volatile found = hpx::find(policy, d.a.begin(),
                                                d.a.end(), -1.0) != d.a.end();
                (void) found;
            }
            else if (name == "minmax_element")
            {
                auto const r =
                    hpx::minmax_element(policy, d.a.begin(), d.a.end());
                double const volatile m = *r.min;
                (void) m;
            }
            else if (name == "unique")
            {
                // random doubles: no two neighbours are equal, so the input
                // stays as it is
                bool const volatile end =
                    hpx::unique(policy, d.a.begin(), d.a.end()) == d.a.end();
                (void) end;
            }
            else
            {
                auto const half = static_cast<std::ptrdiff_t>(d.b.size() / 2);
                hpx::merge(policy, d.b.begin(), d.b.begin() + half,
                    d.b.begin() + half, d.b.end(), d.c.begin());
            }
        }

        // the bounds of part i of n elements split into parts parts that
        // differ by at most one element, without forming n * i (which may
        // overflow a 32-bit size_t)
        std::pair<std::ptrdiff_t, std::ptrdiff_t> part_bounds(
            std::size_t const n, std::size_t const parts, std::size_t const i)
        {
            std::size_t const quotient = n / parts;
            std::size_t const remainder = n % parts;
            std::size_t const first = i * quotient + (std::min) (i, remainder);
            std::size_t const last = first + quotient + (i < remainder ? 1 : 0);
            return {static_cast<std::ptrdiff_t>(first),
                static_cast<std::ptrdiff_t>(last)};
        }

        // writes the inputs in a loop of one index per worker, index i the
        // block that index workers - 1 - i reads in a loop of all of them.
        // Best effort: an executor with a dynamic schedule (the suspending
        // fork-join executor's default) may run several indices on one
        // worker, and the measured loop may read a block on the worker that
        // wrote it (see table_shape_time).
        template <typename Exec>
        void write_foreign(
            Exec const& exec, std::size_t const workers, table_data& d)
        {
            std::size_t const n = d.a.size();
            hpx::experimental::for_loop(
                hpx::execution::par.on(exec).with(ex::static_chunk_size(1)),
                std::size_t(0), workers, [&](std::size_t const i) {
                    auto const [first, last] =
                        part_bounds(n, workers, workers - 1 - i);
                    std::copy(d.values_a.begin() + first,
                        d.values_a.begin() + last, d.a.begin() + first);
                    std::copy(d.values_b.begin() + first,
                        d.values_b.begin() + last, d.b.begin() + first);
                });
        }

        // writes the eviction buffer in a loop of one index per worker; best
        // effort, as write_foreign: one worker may write all of it
        template <typename Exec>
        void evict(Exec const& exec, std::size_t const workers,
            std::vector<char>& buffer, char const value)
        {
            std::size_t const n = buffer.size();
            hpx::experimental::for_loop(
                hpx::execution::par.on(exec).with(ex::static_chunk_size(1)),
                std::size_t(0), workers, [&](std::size_t const i) {
                    auto const [first, last] = part_bounds(n, workers, i);
                    std::fill(
                        buffer.begin() + first, buffer.begin() + last, value);
                });
        }

        // Twice the caches above the pool's processing units at their
        // largest level: each PU's share of the cache above it, summed over
        // the pool's PUs; at least twice the largest single cache (for a
        // cache the pool uses only part of) and 16 MB. The data of a loop
        // stays in the caches of the pool's PUs, so those are all that
        // need clearing.
        std::size_t default_evict_bytes()
        {
            auto const& topo = hpx::threads::create_topology();
            hpx::threads::mask_type const pool_pus =
                hpx::threads::detail::get_self_or_default_pool()
                    ->get_used_processing_units();
            std::size_t const pus = topo.get_number_of_pus();
            std::size_t largest = 0;
            std::size_t largest_single = 0;
            for (int level = 1; level <= 5; ++level)
            {
                std::size_t total = 0;
                for (std::size_t pu = 0; pu != pus; ++pu)
                {
                    if (!hpx::threads::test(pool_pus, pu))
                        continue;
                    hpx::threads::cache_info const info =
                        topo.get_cache_info(pu, level);
                    if (info.pus != 0)
                        total += info.size / info.pus;
                    largest_single = (std::max) (largest_single, info.size);
                }
                largest = (std::max) (largest, total);
            }
            return (std::max) ({2 * largest, 2 * largest_single,
                std::size_t(16) << 20});
        }

        double median_of(std::vector<double> values)
        {
            std::sort(values.begin(), values.end());
            std::size_t const middle = values.size() / 2;
            return values.size() % 2 != 0 ?
                values[middle] :
                (values[middle - 1] + values[middle]) / 2.0;
        }

        // the loops round-robin with task_size_chunk_size, so that the first
        // case doesn't pay for the start of the executor's workers, the
        // first touch of the data and the clock speed going up
        template <typename Exec>
        void warm_up(Exec const& exec, std::vector<std::string> const& loops,
            std::size_t const elements)
        {
            table_data d(elements);
            auto const policy =
                hpx::execution::par.on(exec).with(ex::task_size_chunk_size());
            auto const start = std::chrono::steady_clock::now();
            while (std::chrono::steady_clock::now() - start <
                std::chrono::milliseconds(200))
            {
                for (std::string const& name : loops)
                    run_loop(name, policy, d);
            }
        }

        template <typename Exec>
        void measure_executor(Exec const& exec, std::string const& executor,
            std::size_t const pool_size, chunk_table_options const& options,
            std::size_t const evict_bytes, std::vector<table_shape_time>& out)
        {
            std::vector<std::size_t> core_counts;
            for (std::size_t cores = 1; cores < pool_size; cores *= 2)
                core_counts.push_back(cores);
            core_counts.push_back(pool_size);

            bool const any_cold =
                std::find(options.placements.begin(), options.placements.end(),
                    "cold") != options.placements.end();
            std::vector<char> buffer(any_cold ? evict_bytes : 0);
            if (!options.sizes.empty())
                warm_up(exec, options.loops, options.sizes.back());

            auto const base = hpx::execution::par.on(exec);
            char value = 0;
            for (std::size_t const elements : options.sizes)
            {
                table_data d(elements);
                for (std::string const& loop : options.loops)
                {
                    // the work task_size_chunk_size estimates, in an untimed
                    // run
                    std::int64_t iteration_ps = 0;
                    run_loop(loop,
                        base.with(detail::table_recording_chunk_size{
                            {}, &iteration_ps}),
                        d);
                    double const work_us = static_cast<double>(iteration_ps) *
                        static_cast<double>(elements) / 1e6;

                    for (std::string const& where : options.placements)
                    {
                        // the shapes in turns: each repetition runs every
                        // shape once, so that a state of the workers that
                        // lasts hits all of them alike
                        std::vector<std::vector<double>> times(
                            core_counts.size());
                        for (std::size_t rep = 0; rep != options.repeats; ++rep)
                        {
                            for (std::size_t s = 0; s != core_counts.size();
                                ++s)
                            {
                                auto const policy =
                                    base.with(detail::table_cores_shape{
                                        {}, core_counts[s]});

                                if (where == "warm")
                                    run_loop(loop, policy, d);
                                else if (where == "foreign")
                                    write_foreign(exec, pool_size, d);
                                else
                                    evict(exec, pool_size, buffer, ++value);

                                auto const t0 =
                                    std::chrono::steady_clock::now();
                                run_loop(loop, policy, d);
                                times[s].push_back(
                                    std::chrono::duration<double, std::micro>(
                                        std::chrono::steady_clock::now() - t0)
                                        .count());
                            }
                        }
                        for (std::size_t s = 0; s != core_counts.size(); ++s)
                        {
                            out.push_back(table_shape_time{executor, pool_size,
                                loop, elements, where, work_us, core_counts[s],
                                median_of(times[s])});
                        }
                    }
                }
            }
        }
    }    // namespace

    std::vector<table_shape_time> measure_table_times(
        chunk_table_options const& options)
    {
        for (std::string const& loop : options.loops)
            check_loop(loop);
        for (std::string const& where : options.placements)
        {
            if (where != "warm" && where != "foreign" && where != "cold")
            {
                throw std::invalid_argument(
                    "measure_table_times: unknown placement " + where);
            }
        }
        if (options.repeats == 0)
        {
            throw std::invalid_argument(
                "measure_table_times: at least one repetition is needed");
        }
        // a loop needs elements (minmax_element returns no element for an
        // empty range, and merge two halves)
        for (std::size_t const elements : options.sizes)
        {
            if (elements < 2)
            {
                throw std::invalid_argument(
                    "measure_table_times: a size of at least 2 elements is "
                    "needed, not " +
                    std::to_string(elements));
            }
        }

        std::size_t const pool_size =
            ex::processing_units_count(hpx::execution::parallel_executor());
        std::size_t const evict_bytes = options.evict_bytes != 0 ?
            options.evict_bytes :
            default_evict_bytes();

        // one executor after the other, each destroyed before the next is
        // created, so that the waiting workers of one don't disturb the
        // other
        std::vector<table_shape_time> times;
        measure_executor(hpx::execution::parallel_executor(), "parallel",
            pool_size, options, evict_bytes, times);
        {
            ex::suspending_fork_join_executor const exec;
            measure_executor(exec, "suspending_fork_join", pool_size, options,
                evict_bytes, times);
        }
        return times;
    }

    std::string to_line(table_shape_time const& time)
    {
        std::ostringstream os;
        os << std::setprecision(9) << "table " << time.executor << ' '
           << time.pool_size << ' ' << time.loop << ' ' << time.elements << ' '
           << time.placement << ' ' << time.work_us << ' ' << time.cores << ' '
           << time.median_us;
        return os.str();
    }

    std::optional<table_shape_time> table_time_from_line(
        std::string const& line)
    {
        std::istringstream in(line);
        std::string tag;
        table_shape_time time;
        if (!(in >> tag >> time.executor >> time.pool_size >> time.loop >>
                time.elements >> time.placement >> time.work_us >> time.cores >>
                time.median_us) ||
            tag != "table")
        {
            return std::nullopt;
        }
        std::string rest;
        if (in >> rest)
            return std::nullopt;
        return time;
    }

    namespace {

        // the median of the values, the lower one of the two in the middle
        // for an even number
        double lower_median(std::vector<double> values)
        {
            std::sort(values.begin(), values.end());
            return values[(values.size() - 1) / 2];
        }

        using shape_key = std::tuple<std::string, std::size_t, std::string,
            std::size_t, std::string, std::size_t>;

        shape_key key_of(table_shape_time const& t)
        {
            return {t.executor, t.pool_size, t.loop, t.elements, t.placement,
                t.cores};
        }
    }    // namespace

    std::vector<table_shape_time> median_of_table_runs(
        std::vector<table_shape_time> const& times)
    {
        std::vector<shape_key> order;
        std::map<shape_key, std::pair<std::vector<double>, std::vector<double>>>
            runs;
        std::map<shape_key, table_shape_time> first;
        for (table_shape_time const& t : times)
        {
            shape_key const key = key_of(t);
            auto [it, added] = runs.try_emplace(key);
            if (added)
            {
                order.push_back(key);
                first.emplace(key, t);
            }
            it->second.first.push_back(t.median_us);
            it->second.second.push_back(t.work_us);
        }

        std::vector<table_shape_time> result;
        result.reserve(order.size());
        for (shape_key const& key : order)
        {
            table_shape_time t = first.at(key);
            auto const& [medians, works] = runs.at(key);
            t.median_us = lower_median(medians);
            t.work_us = lower_median(works);
            result.push_back(HPX_MOVE(t));
        }
        return result;
    }

    namespace {

        // the largest work a table may have, in picoseconds
        constexpr double max_ps = ex::detail::max_cores_by_work_us * 1e6;

        // Whether a breakpoint can tell a loop of the work below from one of
        // the work above (in picoseconds): the runtime reads a breakpoint
        // in whole picoseconds, up to max_ps, and gives a loop the cores of
        // the last one at or below its work, so there must be a whole
        // picosecond above the lower work and at most the upper one.
        bool breakpoint_between(double const below, double const above)
        {
            return std::floor(below) + 1.0 <=
                (std::min) (std::floor(above), max_ps);
        }
    }    // namespace

    std::vector<cores_by_work_breakpoint> learn_cores_by_work(
        std::vector<table_shape_time> const& times)
    {
        if (times.empty())
            return {};
        std::string const& executor = times.front().executor;
        std::size_t const pool_size = times.front().pool_size;

        // a case: one loop, number of elements and placement, with its time
        // by cores; a group: the cases of one loop and number of elements,
        // which share the work
        using case_key = std::tuple<std::string, std::size_t, std::string>;
        using group_key = std::pair<std::string, std::size_t>;
        std::map<case_key, std::map<std::size_t, double>> cases;
        std::map<group_key, std::vector<double>> works;
        for (table_shape_time const& t : times)
        {
            if (t.executor != executor || t.pool_size != pool_size ||
                !(t.median_us > 0.0))
            {
                continue;
            }
            cases[case_key{t.loop, t.elements, t.placement}][t.cores] =
                t.median_us;
            works[group_key{t.loop, t.elements}].push_back(t.work_us);
        }

        // the core counts measured for every case
        std::set<std::size_t> common;
        bool first_case = true;
        for (auto const& [key, by_cores] : cases)
        {
            std::set<std::size_t> counts;
            for (auto const& [cores, us] : by_cores)
                counts.insert(cores);
            if (first_case)
            {
                common = HPX_MOVE(counts);
                first_case = false;
            }
            else
            {
                std::set<std::size_t> both;
                std::set_intersection(common.begin(), common.end(),
                    counts.begin(), counts.end(),
                    std::inserter(both, both.end()));
                common = HPX_MOVE(both);
            }
        }
        std::vector<std::size_t> const cs(common.begin(), common.end());
        if (cs.empty())
            return {};

        // the groups with a work, in the order of it
        struct group
        {
            double work_us;
            std::vector<std::map<std::size_t, double> const*> cases;
        };
        std::vector<group> groups;
        for (auto const& [key, w] : works)
        {
            double const work_us = lower_median(w);
            if (!(work_us > 0.0))
                continue;
            group g{work_us, {}};
            for (auto const& [ck, by_cores] : cases)
            {
                if (std::get<0>(ck) == key.first &&
                    std::get<1>(ck) == key.second)
                {
                    g.cases.push_back(&by_cores);
                }
            }
            groups.push_back(HPX_MOVE(g));
        }
        if (groups.empty())
            return {};
        std::stable_sort(
            groups.begin(), groups.end(), [](group const& l, group const& r) {
                return l.work_us < r.work_us;
            });

        // Groups no breakpoint of the table can tell apart are one
        // decision: those of the same work, those less than a picosecond
        // apart (the runtime's precision), and those above the largest work
        // a table may have (ex::detail::max_cores_by_work_us). A unit spans
        // the works of its groups.
        struct unit
        {
            double low_ps;
            double high_ps;
            std::vector<std::map<std::size_t, double> const*> cases;
        };
        std::vector<unit> units;
        for (group& g : groups)
        {
            double const work_ps = std::round(g.work_us * 1e6);
            if (!units.empty() &&
                !breakpoint_between(units.back().high_ps, work_ps))
            {
                units.back().high_ps = work_ps;
                units.back().cases.insert(
                    units.back().cases.end(), g.cases.begin(), g.cases.end());
            }
            else
            {
                units.push_back(unit{work_ps, work_ps, HPX_MOVE(g.cases)});
            }
        }

        // the cost of a group on a core count: the sum over its cases of the
        // log of the time over the case's best
        auto const cost = [&](unit const& u, std::size_t const c) {
            double sum = 0.0;
            for (auto const* by_cores : u.cases)
            {
                double best = (std::numeric_limits<double>::max)();
                for (auto const& [cores, us] : *by_cores)
                    best = (std::min) (best, us);
                sum += std::log(by_cores->at(c) / best);
            }
            return sum;
        };

        // the cheapest core counts that never fall with the work (dynamic
        // programming over the units in the order of their work)
        std::vector<double> prev(cs.size(), 0.0);
        std::vector<std::vector<std::size_t>> back;
        for (unit const& g : units)
        {
            std::vector<double> cur(cs.size());
            std::vector<std::size_t> arg(cs.size());
            double best = (std::numeric_limits<double>::max)();
            std::size_t best_index = 0;
            for (std::size_t i = 0; i != cs.size(); ++i)
            {
                if (prev[i] < best)
                {
                    best = prev[i];
                    best_index = i;
                }
                cur[i] = best + cost(g, cs[i]);
                arg[i] = best_index;
            }
            back.push_back(HPX_MOVE(arg));
            prev = HPX_MOVE(cur);
        }
        std::size_t i = static_cast<std::size_t>(
            std::min_element(prev.begin(), prev.end()) - prev.begin());
        std::vector<std::size_t> path(units.size());
        for (std::size_t g = units.size(); g-- != 0;)
        {
            path[g] = cs[i];
            i = back[g][i];
        }

        // a breakpoint at each change of the cores, at the geometric mean of
        // the works around it in whole picoseconds (see breakpoint_between),
        // at most the largest work a table may have: a change above it takes
        // effect from there
        std::vector<cores_by_work_breakpoint> table;
        if (path.front() != 1)
        {
            table.push_back(
                {(std::min) (std::floor(units.front().low_ps / 2.0), max_ps) /
                        1e6,
                    path.front()});
        }
        for (std::size_t g = 1; g != units.size(); ++g)
        {
            if (path[g] == path[g - 1])
                continue;
            double const below = units[g - 1].high_ps;
            double const above = units[g].low_ps;
            double const work_ps = std::clamp(
                std::round(std::sqrt(below * above)), std::floor(below) + 1.0,
                (std::min) (std::floor(above), max_ps));
            if (!table.empty() && !(work_ps / 1e6 > table.back().work_us))
                table.back().cores = path[g];
            else
                table.push_back({work_ps / 1e6, path[g]});
        }
        return table;
    }

    std::vector<std::string> loops_without_work(
        std::vector<table_shape_time> const& times)
    {
        std::vector<std::string> loops;
        for (table_shape_time const& t : times)
        {
            if (!(t.work_us > 0.0) &&
                std::find(loops.begin(), loops.end(), t.loop) == loops.end())
            {
                loops.push_back(t.loop);
            }
        }
        return loops;
    }

    std::string cores_by_work_text(
        std::vector<cores_by_work_breakpoint> const& table)
    {
        // the work as written (whole picoseconds, without trailing zeros),
        // and the cores
        std::vector<std::pair<std::string, std::size_t>> entries;
        double last = -1.0;
        for (cores_by_work_breakpoint const& b : table)
        {
            if (!(b.work_us >= 0.0) ||
                b.work_us > ex::detail::max_cores_by_work_us || b.cores == 0)
                continue;
            std::ostringstream os;
            os << std::fixed << std::setprecision(6) << b.work_us;
            std::string work = os.str();
            work.erase(work.find_last_not_of('0') + 1);
            if (work.back() == '.')
                work.pop_back();
            double const written = std::stod(work);
            if (!entries.empty() && !(written > last))
            {
                entries.back().second = b.cores;
                continue;
            }
            entries.emplace_back(HPX_MOVE(work), b.cores);
            last = written;
        }

        std::string text;
        for (auto const& [work, cores] : entries)
        {
            if (!text.empty())
                text += ',';
            text += work + ':' + std::to_string(cores);
        }
        return text;
    }

    namespace {

        // the cores of a table for a work: those of the last breakpoint at
        // or below it, one below the first
        std::size_t table_cores(
            std::vector<cores_by_work_breakpoint> const& table,
            double const work_us)
        {
            std::size_t cores = 1;
            for (cores_by_work_breakpoint const& b : table)
            {
                if (work_us < b.work_us)
                    break;
                cores = b.cores;
            }
            return cores;
        }

        std::string fixed2(double const value)
        {
            std::ostringstream os;
            os << std::fixed << std::setprecision(2) << value;
            return os.str();
        }
    }    // namespace

    void add_cores_by_work_settings(std::vector<ini_section>& sections,
        std::vector<table_shape_time> const& times)
    {
        // the times of each executor and pool size, in the order of their
        // first appearance
        std::vector<std::pair<std::string, std::size_t>> order;
        std::map<std::pair<std::string, std::size_t>,
            std::vector<table_shape_time>>
            by_pool;
        for (table_shape_time const& t : times)
        {
            auto const key = std::make_pair(t.executor, t.pool_size);
            auto [it, added] = by_pool.try_emplace(key);
            if (added)
                order.push_back(key);
            it->second.push_back(t);
        }

        for (auto const& key : order)
        {
            std::vector<table_shape_time> const& pool = by_pool.at(key);
            std::vector<cores_by_work_breakpoint> const table =
                learn_cores_by_work(pool);
            std::string const text = cores_by_work_text(table);
            if (text.empty())
                continue;

            // the table as HPX reads it from the file: what the replay below
            // and the runtime use
            std::vector<cores_by_work_breakpoint> written;
            for (auto const& entry : ex::detail::parse_cores_by_work(text))
                written.push_back({entry.work_ps / 1e6, entry.cores});
            if (written.empty())
            {
                throw std::logic_error(
                    "add_cores_by_work_settings: the learned table " + text +
                    " is not one HPX reads");
            }

            // the table replayed on its own times: the geometric mean of
            // each case's time with the table's cores over its best
            std::map<std::tuple<std::string, std::size_t, std::string>,
                std::map<std::size_t, table_shape_time const*>>
                cases;
            for (table_shape_time const& t : pool)
                cases[{t.loop, t.elements, t.placement}][t.cores] = &t;
            double log_sum = 0.0;
            std::size_t count = 0;
            for (auto const& [ck, by_cores] : cases)
            {
                double best = (std::numeric_limits<double>::max)();
                for (auto const& [cores, t] : by_cores)
                    best = (std::min) (best, t->median_us);
                auto const it = by_cores.find(
                    table_cores(written, by_cores.begin()->second->work_us));
                if (it == by_cores.end() || !(best > 0.0))
                    continue;
                log_sum += std::log(it->second->median_us / best);
                ++count;
            }

            std::string const name = "hpx.task_size_chunk_size." + key.first +
                "." + std::to_string(key.second);
            tuned_setting setting{name + ".cores_by_work_us", text,
                "the core counts that grow with the work and come closest to "
                "the best of " +
                    std::to_string(cases.size()) + " cases of fixed shapes (" +
                    std::to_string(key.second) +
                    " workers; their time over the best: " +
                    (count == 0 ? std::string("-") :
                                  fixed2(std::exp(
                                      log_sum / static_cast<double>(count)))) +
                    ")",
                false};

            auto const it = std::find_if(sections.begin(), sections.end(),
                [&](ini_section const& s) { return s.name == name; });
            if (it != sections.end())
                it->settings.push_back(HPX_MOVE(setting));
            else
                sections.push_back(ini_section{name, {HPX_MOVE(setting)}});
        }
    }
}    // namespace hpx::tuning
