//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/tuning/chunk_costs.hpp>
#include <hpx/tuning/ini_file.hpp>
#include <hpx/tuning/statistics.hpp>
#include <hpx/tuning/tuned_setting.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iomanip>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace hpx::tuning {

    std::vector<std::string> chunk_executors()
    {
        return {"parallel", "fork_join", "suspending_fork_join"};
    }

    namespace {

        // The regions of one executor on the given number of workers
        // (cores) for each number of indices: a few to warm up, then repeats
        // samples of options.regions regions each. A region is a parallel
        // loop, as task_size_chunk_size chunks loops: its time is what such
        // a loop costs, the algorithm's part included.
        template <typename Executor>
        void measure_executor(Executor const& exec, std::string const& name,
            std::size_t const pool_size, std::size_t const cores,
            chunk_cost_options const& options, std::vector<region_time>& times)
        {
            std::size_t const largest = cores *
                (options.multiples.empty() ?
                        1 :
                        *std::max_element(options.multiples.begin(),
                            options.multiples.end()));
            std::vector<std::size_t> data(largest, 0);
            auto body = [&data](std::size_t const i) { data[i] += i; };

            // The regions measure the executor on the given number of
            // workers, so nothing may choose the cores or the chunks from the
            // body's run time. The loop's parameters fix both, a chunk per
            // index on cores workers, and replace the executor's default
            // ones, which are task_size_chunk_size where HPX was configured
            // with HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS; the body has no task
            // size either.
            static_assert(hpx::traits::get_task_size<decltype(body)>::value ==
                    hpx::threads::task_size::unknown,
                "the measured body must not have a task size");
            auto const policy = hpx::execution::par.on(exec).with(
                hpx::execution::experimental::static_chunk_size(1),
                hpx::execution::experimental::num_cores(cores));
            auto const region = [&](std::size_t const indices) {
                hpx::experimental::for_loop(
                    policy, std::size_t(0), indices, body);
            };

            for (std::size_t const multiple : options.multiples)
            {
                std::size_t const indices = multiple * cores;

                for (std::size_t i = 0; i != 10; ++i)
                {
                    region(indices);
                }

                std::vector<double> samples;
                samples.reserve(options.repeats);
                for (std::size_t r = 0; r != options.repeats; ++r)
                {
                    auto const start = std::chrono::steady_clock::now();
                    for (std::size_t i = 0; i != options.regions; ++i)
                    {
                        region(indices);
                    }
                    std::chrono::duration<double, std::micro> const elapsed =
                        std::chrono::steady_clock::now() - start;
                    samples.push_back(elapsed.count() /
                        static_cast<double>(
                            (std::max) (options.regions, std::size_t(1))));
                }
                times.push_back(region_time{name, pool_size, cores, indices,
                    summarize(HPX_MOVE(samples))});
            }
        }

        // a value with about three significant digits: 2.50, 0.593, 15.6
        std::string number(double const value)
        {
            double const magnitude = value < 0 ? -value : value;
            int const decimals = magnitude >= 100.0 ? 0 :
                magnitude >= 10.0                   ? 1 :
                magnitude >= 1.0                    ? 2 :
                                                      3;
            std::ostringstream os;
            os << std::fixed << std::setprecision(decimals) << value;
            return os.str();
        }
    }    // namespace

    std::vector<region_time> measure_region_times(
        chunk_cost_options const& options)
    {
        namespace ex = hpx::execution::experimental;

        std::size_t const pool_size =
            ex::processing_units_count(hpx::execution::parallel_executor());
        std::vector<region_time> times;

        // the regions on the whole pool, then on the narrow numbers of
        // workers, as task_size_chunk_size runs a loop on fewer cores: the
        // loop narrows the executor (with_processing_units_count), or runs
        // on all workers of an executor that can't run on fewer
        auto const measure = [&](auto const& exec, std::string const& name) {
            measure_executor(exec, name, pool_size, pool_size, options, times);
            for (std::size_t const cores : options.narrow_cores)
            {
                if (cores == 0 || cores >= pool_size)
                    continue;
                measure_executor(exec, name, pool_size, cores, options, times);
            }
        };

        // one executor after the other, each destroyed before the next is
        // created, so that the waiting workers of one don't disturb the
        // others
        measure(hpx::execution::parallel_executor(), "parallel");
        {
            ex::fork_join_executor const exec;
            measure(exec, "fork_join");
        }
        {
            ex::suspending_fork_join_executor const exec;
            measure(exec, "suspending_fork_join");
        }
        return times;
    }

    std::string to_line(region_time const& time)
    {
        std::ostringstream os;
        os << std::setprecision(17) << time.executor << ' ' << time.pool_size
           << ' ' << time.cores << ' ' << time.indices << ' '
           << time.time_us.count << ' ' << time.time_us.min << ' '
           << time.time_us.q1 << ' ' << time.time_us.median << ' '
           << time.time_us.q3 << ' ' << time.time_us.p90 << ' '
           << time.time_us.max;
        return os.str();
    }

    std::optional<region_time> from_line(std::string const& line)
    {
        std::istringstream is(line);
        region_time time;
        if (!(is >> time.executor >> time.pool_size >> time.cores >>
                time.indices >> time.time_us.count >> time.time_us.min >>
                time.time_us.q1 >> time.time_us.median >> time.time_us.q3 >>
                time.time_us.p90 >> time.time_us.max))
        {
            return std::nullopt;
        }
        std::string rest;
        if (is >> rest)
            return std::nullopt;
        return time;
    }

    std::vector<region_time> median_of_runs(
        std::vector<region_time> const& times)
    {
        using key_type =
            std::tuple<std::string, std::size_t, std::size_t, std::size_t>;
        std::vector<key_type> order;
        std::map<key_type, std::vector<region_time const*>> runs;
        for (region_time const& t : times)
        {
            key_type key(t.executor, t.pool_size, t.cores, t.indices);
            auto& run = runs[key];
            if (run.empty())
                order.push_back(key);
            run.push_back(&t);
        }

        std::vector<region_time> combined;
        combined.reserve(order.size());
        for (key_type const& key : order)
        {
            auto& run = runs[key];
            std::sort(run.begin(), run.end(),
                [](region_time const* a, region_time const* b) {
                    return a->time_us.median < b->time_us.median;
                });
            combined.push_back(*run[(run.size() - 1) / 2]);
        }
        return combined;
    }

    std::vector<chunk_cost> fit_chunk_costs(
        std::vector<region_time> const& times)
    {
        // the region times of each executor, pool size and number of
        // workers, in the order of their first appearance
        using key_type = std::tuple<std::string, std::size_t, std::size_t>;
        std::vector<key_type> order;
        std::map<key_type, std::vector<region_time const*>> groups;
        for (region_time const& t : times)
        {
            key_type const key(t.executor, t.pool_size, t.cores);
            auto& group = groups[key];
            if (group.empty())
                order.push_back(key);
            group.push_back(&t);
        }

        std::vector<chunk_cost> costs;
        for (auto const& key : order)
        {
            auto group = groups[key];
            std::size_t const n = std::get<2>(key);
            if (group.size() < 2 || n == 0)
                continue;
            std::sort(group.begin(), group.end(),
                [](region_time const* a, region_time const* b) {
                    return a->indices < b->indices;
                });

            // t = r + k * o, k = indices / n, by least squares
            double mean_k = 0.0;
            double mean_t = 0.0;
            for (region_time const* t : group)
            {
                mean_k +=
                    static_cast<double>(t->indices) / static_cast<double>(n);
                mean_t += t->time_us.median;
            }
            mean_k /= static_cast<double>(group.size());
            mean_t /= static_cast<double>(group.size());

            double sxx = 0.0;
            double sxy = 0.0;
            for (region_time const* t : group)
            {
                double const k =
                    static_cast<double>(t->indices) / static_cast<double>(n) -
                    mean_k;
                sxx += k * k;
                sxy += k * (t->time_us.median - mean_t);
            }

            chunk_cost cost;
            cost.executor = std::get<0>(key);
            cost.pool_size = std::get<1>(key);
            cost.cores = n;
            cost.chunk_us = sxx > 0.0 ? sxy / sxx : 0.0;
            cost.region_us = mean_t - cost.chunk_us * mean_k;

            // the median for as many indices as workers, else for the
            // fewest indices measured
            cost.time_at_pool_size_us = group.front()->time_us.median;
            for (region_time const* t : group)
            {
                double const k =
                    static_cast<double>(t->indices) / static_cast<double>(n);
                double const fitted = cost.region_us + k * cost.chunk_us;
                cost.residual_us = (std::max) (cost.residual_us,
                    t->time_us.median > fitted ? t->time_us.median - fitted :
                                                 fitted - t->time_us.median);
                if (t->indices == n)
                    cost.time_at_pool_size_us = t->time_us.median;
                if (t->time_us.median > 0.0)
                {
                    cost.spread = (std::max) (cost.spread,
                        (t->time_us.q3 - t->time_us.q1) / t->time_us.median);
                }
            }
            costs.push_back(cost);
        }
        return costs;
    }

    char const* to_string(chunk_rule const rule) noexcept
    {
        return rule == chunk_rule::fitted ? "fitted" : "ratio";
    }

    std::optional<chunk_rule> chunk_rule_from_string(
        std::string const& name) noexcept
    {
        if (name == "fitted")
            return chunk_rule::fitted;
        if (name == "ratio")
            return chunk_rule::ratio;
        return std::nullopt;
    }

    std::vector<ini_section> chunk_sections(
        std::vector<chunk_cost> const& costs,
        double const default_min_chunk_time_us, chunk_rule const rule,
        std::size_t const chunks_per_core)
    {
        double const k =
            static_cast<double>((std::max) (chunks_per_core, std::size_t(1)));

        // parallel_executor's costs for each pool size, and each executor's
        // on two workers (the floor)
        std::map<std::size_t, chunk_cost const*> reference;
        std::map<std::pair<std::string, std::size_t>, chunk_cost const*> two;
        for (chunk_cost const& c : costs)
        {
            if (c.executor == "parallel" && c.cores == c.pool_size)
                reference[c.pool_size] = &c;
            if (c.cores == 2 && c.pool_size > 2)
                two[std::make_pair(c.executor, c.pool_size)] = &c;
        }

        struct value
        {
            std::size_t pool_size;
            double min_chunk_time_us;
            std::string reason;
        };
        std::vector<std::pair<std::string, std::vector<value>>> executors;

        for (chunk_cost const& c : costs)
        {
            if (c.cores != c.pool_size)
                continue;
            auto const ref = reference.find(c.pool_size);
            if (ref == reference.end())
                continue;
            chunk_cost const& p = *ref->second;
            std::string const workers =
                " at " + std::to_string(c.pool_size) + " workers";

            value v{c.pool_size, default_min_chunk_time_us, ""};
            if (rule == chunk_rule::fitted)
            {
                double const p_cost = p.chunk_us + p.region_us / k;
                double const f =
                    p_cost > 0.0 ? default_min_chunk_time_us / p_cost : 0.0;
                if (c.executor != "parallel")
                    v.min_chunk_time_us = f * (c.chunk_us + c.region_us / k);
                v.reason = "region " + number(c.region_us) + " us, chunk " +
                    number(c.chunk_us) + " us, f " + number(f) + workers +
                    " (fitted for " + std::to_string(chunks_per_core) +
                    " chunks per core; residual " + number(c.residual_us) +
                    " us, spread " + number(100.0 * c.spread) + "%)";
            }
            else
            {
                if (c.executor != "parallel" && p.time_at_pool_size_us > 0.0)
                {
                    v.min_chunk_time_us = default_min_chunk_time_us *
                        c.time_at_pool_size_us / p.time_at_pool_size_us;
                }
                v.reason = "region of " + std::to_string(c.pool_size) +
                    " indices " + number(c.time_at_pool_size_us) +
                    " us against " + number(p.time_at_pool_size_us) +
                    " us of parallel_executor" + workers + " (ratio; spread " +
                    number(100.0 * c.spread) + "%)";
            }

            // the floor: the step from one core to two has to pay
            if (auto const narrow =
                    two.find(std::make_pair(c.executor, c.pool_size));
                narrow != two.end())
            {
                chunk_cost const& t = *narrow->second;
                double const floor = t.chunk_us + t.region_us / k;
                bool const raised =
                    c.executor != "parallel" && v.min_chunk_time_us < floor;
                if (raised)
                    v.min_chunk_time_us = floor;
                v.reason += std::string(raised ? "; raised to" : "; floor") +
                    " " + number(floor) +
                    " us, the step to two workers (region " +
                    number(t.region_us) + " us, chunk " + number(t.chunk_us) +
                    " us)";
            }

            auto it = std::find_if(executors.begin(), executors.end(),
                [&](auto const& e) { return e.first == c.executor; });
            if (it == executors.end())
            {
                executors.emplace_back(c.executor, std::vector<value>{});
                it = std::prev(executors.end());
            }
            it->second.push_back(HPX_MOVE(v));
        }

        std::vector<ini_section> sections;
        for (auto& [executor, values] : executors)
        {
            bool const is_default = executor == "parallel";
            std::string const name = "hpx.task_size_chunk_size." + executor;

            std::sort(values.begin(), values.end(),
                [](value const& a, value const& b) {
                    return a.pool_size < b.pool_size;
                });

            // for the pool sizes that weren't measured: the largest one's
            value const& largest = values.back();
            sections.push_back(ini_section{name,
                {tuned_setting{name + ".min_chunk_time_us",
                    number(largest.min_chunk_time_us),
                    "the value of " + std::to_string(largest.pool_size) +
                        " workers, for the pool sizes not measured",
                    is_default}}});

            for (value const& v : values)
            {
                std::string const size_name =
                    name + "." + std::to_string(v.pool_size);
                sections.push_back(ini_section{size_name,
                    {tuned_setting{size_name + ".min_chunk_time_us",
                        number(v.min_chunk_time_us), v.reason, is_default}}});
            }
        }
        return sections;
    }

    void add_chunking_cost_settings(std::vector<ini_section>& sections,
        std::vector<chunk_cost> const& costs, std::size_t const chunks_per_core)
    {
        double const k =
            static_cast<double>((std::max) (chunks_per_core, std::size_t(1)));
        auto const region = [k](chunk_cost const& c) {
            return c.region_us + k * c.chunk_us;
        };

        // each executor's costs on two workers, for each pool size
        std::map<std::pair<std::string, std::size_t>, chunk_cost const*> two;
        for (chunk_cost const& c : costs)
        {
            if (c.cores == 2 && c.pool_size > 2)
                two[std::make_pair(c.executor, c.pool_size)] = &c;
        }

        // the settings of each executor and pool size, and of the largest
        // pool size of each executor
        std::map<std::string, std::vector<tuned_setting>> by_section;
        std::map<std::string, std::pair<std::size_t, std::string>> largest;
        for (chunk_cost const& c : costs)
        {
            if (c.cores != c.pool_size)
                continue;
            auto const narrow =
                two.find(std::make_pair(c.executor, c.pool_size));
            if (narrow == two.end())
                continue;
            chunk_cost const& t = *narrow->second;

            std::string const name = "hpx.task_size_chunk_size." + c.executor;
            std::string const size_name =
                name + "." + std::to_string(c.pool_size);
            std::string const at = " (" + std::to_string(chunks_per_core) +
                " chunks per core, " + std::to_string(c.pool_size) +
                " workers)";

            double const r2 = region(t);
            double const r_pool = region(c);
            std::vector<tuned_setting> settings;
            settings.push_back(tuned_setting{size_name + ".start_cost_ns",
                number(2000.0 * r2),
                "twice the region on two workers, " + number(r2) + " us" + at,
                false});
            double const per_core =
                (r_pool - r2) / static_cast<double>(c.pool_size - 2);
            if (per_core > 0.0)
            {
                settings.push_back(tuned_setting{size_name + ".core_cost_ns",
                    number(1000.0 * per_core),
                    "the region on all workers, " + number(r_pool) +
                        " us, over that on two, " + number(r2) +
                        " us, per further worker" + at,
                    false});
            }
            by_section[size_name] = settings;

            auto& l = largest[name];
            if (c.pool_size >= l.first)
                l = {c.pool_size, size_name};
        }

        for (auto const& [name, l] : largest)
        {
            std::vector<tuned_setting> settings;
            for (tuned_setting s : by_section[l.second])
            {
                s.key = name + s.key.substr(l.second.size());
                s.reason = "the value of " + std::to_string(l.first) +
                    " workers, for the pool sizes not measured";
                settings.push_back(HPX_MOVE(s));
            }
            by_section[name] = HPX_MOVE(settings);
        }

        // An executor whose kind has defaults of its own (the
        // parallel_executor and the suspending fork-join executors) loses
        // them with any value of its own, as the minimal run time these
        // sections give it: where its costs weren't measured (no pool size
        // larger than two) or no cost of a core was found, its section for
        // all pool sizes gets those defaults instead of falling back to the
        // global ones, which don't suit it.
        std::string const prefix = "hpx.task_size_chunk_size.";
        for (ini_section const& s : sections)
        {
            if (s.name.compare(0, prefix.size(), prefix) != 0)
                continue;
            std::string const executor = s.name.substr(prefix.size());
            if (executor.find('.') != std::string::npos)
                continue;

            auto const defaults = hpx::execution::experimental::detail::
                get_kind_default_chunking_costs(executor);
            std::vector<tuned_setting>& settings = by_section[s.name];
            auto const add = [&](char const* const key,
                                 std::chrono::nanoseconds const value) {
                std::string const full_key = s.name + "." + key;
                if (value.count() == 0 ||
                    std::any_of(settings.begin(), settings.end(),
                        [&](tuned_setting const& t) {
                            return t.key == full_key;
                        }))
                {
                    return;
                }
                settings.push_back(
                    tuned_setting{full_key, std::to_string(value.count()),
                        "the default of " + executor +
                            " in HPX, not measured; the minimal run time "
                            "written for it turns that default off",
                        false});
            };
            add("start_cost_ns", defaults.start_cost);
            add("core_cost_ns", defaults.core_cost);
        }

        for (ini_section& s : sections)
        {
            auto const it = by_section.find(s.name);
            if (it != by_section.end())
            {
                s.settings.insert(
                    s.settings.end(), it->second.begin(), it->second.end());
            }
        }
    }

    namespace {

        // The chains of one executor for each length: a few to warm up,
        // then repeats samples of options.chains chains each. A chain is
        // built before it is timed, its first task waiting for a promise;
        // the time runs from setting the promise to the end of the last
        // task. Each task is a continuation on the executor (then_execute,
        // as future::then runs it), as an algorithm chains its tasks; an
        // executor that isn't a two-way executor has no futures, so no
        // chains.
        template <typename Executor>
        void measure_chains(Executor const& exec, std::string const& name,
            std::size_t const pool_size, continuation_options const& options,
            std::vector<continuation_time>& times)
        {
            if constexpr (hpx::traits::is_two_way_executor_v<Executor>)
            {
                auto const chain = [&exec](std::size_t const length) {
                    hpx::promise<void> start;
                    hpx::future<void> last = start.get_future();
                    for (std::size_t i = 0; i != length; ++i)
                    {
                        last =
                            last.then(exec, [](hpx::future<void>&& previous) {
                                previous.get();
                            });
                    }

                    auto const begin = std::chrono::steady_clock::now();
                    start.set_value();
                    last.get();
                    return std::chrono::duration<double, std::micro>(
                        std::chrono::steady_clock::now() - begin)
                        .count();
                };

                std::size_t const chains =
                    (std::max) (options.chains, std::size_t(1));
                for (std::size_t const length : options.lengths)
                {
                    for (std::size_t i = 0; i != 10; ++i)
                    {
                        chain(length);
                    }

                    std::vector<double> samples;
                    samples.reserve(options.repeats);
                    for (std::size_t r = 0; r != options.repeats; ++r)
                    {
                        double total = 0.0;
                        for (std::size_t i = 0; i != chains; ++i)
                        {
                            total += chain(length);
                        }
                        samples.push_back(total / static_cast<double>(chains));
                    }
                    times.push_back(continuation_time{
                        name, pool_size, length, summarize(HPX_MOVE(samples))});
                }
            }
        }
    }    // namespace

    std::vector<continuation_time> measure_continuation_times(
        continuation_options const& options)
    {
        namespace ex = hpx::execution::experimental;

        std::size_t const pool_size =
            ex::processing_units_count(hpx::execution::parallel_executor());
        std::vector<continuation_time> times;

        // one executor after the other, as for the regions
        measure_chains(hpx::execution::parallel_executor(), "parallel",
            pool_size, options, times);
        {
            ex::fork_join_executor const exec;
            measure_chains(exec, "fork_join", pool_size, options, times);
        }
        {
            ex::suspending_fork_join_executor const exec;
            measure_chains(
                exec, "suspending_fork_join", pool_size, options, times);
        }
        return times;
    }

    std::string to_line(continuation_time const& time)
    {
        std::ostringstream os;
        os << std::setprecision(17) << "continuation " << time.executor << ' '
           << time.pool_size << ' ' << time.length << ' ' << time.time_us.count
           << ' ' << time.time_us.min << ' ' << time.time_us.q1 << ' '
           << time.time_us.median << ' ' << time.time_us.q3 << ' '
           << time.time_us.p90 << ' ' << time.time_us.max;
        return os.str();
    }

    std::optional<continuation_time> continuation_from_line(
        std::string const& line)
    {
        std::istringstream is(line);
        std::string tag;
        continuation_time time;
        if (!(is >> tag >> time.executor >> time.pool_size >> time.length >>
                time.time_us.count >> time.time_us.min >> time.time_us.q1 >>
                time.time_us.median >> time.time_us.q3 >> time.time_us.p90 >>
                time.time_us.max) ||
            tag != "continuation")
        {
            return std::nullopt;
        }
        std::string rest;
        if (is >> rest)
            return std::nullopt;
        return time;
    }

    std::vector<continuation_time> median_of_continuation_runs(
        std::vector<continuation_time> const& times)
    {
        using key_type = std::tuple<std::string, std::size_t, std::size_t>;
        std::vector<key_type> order;
        std::map<key_type, std::vector<continuation_time const*>> runs;
        for (continuation_time const& t : times)
        {
            key_type key(t.executor, t.pool_size, t.length);
            auto& run = runs[key];
            if (run.empty())
                order.push_back(key);
            run.push_back(&t);
        }

        std::vector<continuation_time> combined;
        combined.reserve(order.size());
        for (key_type const& key : order)
        {
            auto& run = runs[key];
            std::sort(run.begin(), run.end(),
                [](continuation_time const* a, continuation_time const* b) {
                    return a->time_us.median < b->time_us.median;
                });
            combined.push_back(*run[(run.size() - 1) / 2]);
        }
        return combined;
    }

    std::vector<continuation_cost> fit_continuation_costs(
        std::vector<continuation_time> const& times)
    {
        // the chain times of each executor and pool size, in the order of
        // their first appearance
        using key_type = std::pair<std::string, std::size_t>;
        std::vector<key_type> order;
        std::map<key_type, std::vector<continuation_time const*>> groups;
        for (continuation_time const& t : times)
        {
            key_type const key(t.executor, t.pool_size);
            auto& group = groups[key];
            if (group.empty())
                order.push_back(key);
            group.push_back(&t);
        }

        std::vector<continuation_cost> costs;
        for (auto const& key : order)
        {
            auto const& group = groups[key];
            if (group.size() < 2)
                continue;

            // t = c + n * h, by least squares
            double mean_n = 0.0;
            double mean_t = 0.0;
            for (continuation_time const* t : group)
            {
                mean_n += static_cast<double>(t->length);
                mean_t += t->time_us.median;
            }
            mean_n /= static_cast<double>(group.size());
            mean_t /= static_cast<double>(group.size());

            double snn = 0.0;
            double snt = 0.0;
            for (continuation_time const* t : group)
            {
                double const n = static_cast<double>(t->length) - mean_n;
                snn += n * n;
                snt += n * (t->time_us.median - mean_t);
            }
            if (snn <= 0.0)
                continue;

            continuation_cost cost;
            cost.executor = key.first;
            cost.pool_size = key.second;
            cost.continuation_us = snt / snn;
            cost.chain_us = mean_t - cost.continuation_us * mean_n;
            for (continuation_time const* t : group)
            {
                double const fitted = cost.chain_us +
                    static_cast<double>(t->length) * cost.continuation_us;
                cost.residual_us = (std::max) (cost.residual_us,
                    t->time_us.median > fitted ? t->time_us.median - fitted :
                                                 fitted - t->time_us.median);
                if (t->time_us.median > 0.0)
                {
                    cost.spread = (std::max) (cost.spread,
                        (t->time_us.q3 - t->time_us.q1) / t->time_us.median);
                }
            }
            costs.push_back(cost);
        }
        return costs;
    }

    void add_continuation_cost_settings(std::vector<ini_section>& sections,
        std::vector<continuation_cost> const& costs)
    {
        // the setting of each executor and pool size, and the largest pool
        // size of each executor
        std::map<std::string, tuned_setting> by_section;
        std::map<std::string, std::pair<std::size_t, std::string>> largest;
        for (continuation_cost const& c : costs)
        {
            // only a cost the runtime takes, at least a nanosecond and at
            // most a millisecond: a larger one it ignores for the default
            double const continuation_ns = 1000.0 * c.continuation_us;
            if (!(continuation_ns >= 1.0 && continuation_ns <= 1e6))
                continue;

            std::string const name = "hpx.task_size_chunk_size." + c.executor;
            std::string const size_name =
                name + "." + std::to_string(c.pool_size);
            by_section[size_name] = tuned_setting{
                size_name + ".continuation_cost_ns", number(continuation_ns),
                "a chain of continuations grows by " +
                    number(c.continuation_us) + " us per task at " +
                    std::to_string(c.pool_size) + " workers (fitted; chain " +
                    number(c.chain_us) + " us, residual " +
                    number(c.residual_us) + " us, spread " +
                    number(100.0 * c.spread) + "%)",
                false};

            auto& l = largest[name];
            if (c.pool_size >= l.first)
                l = {c.pool_size, size_name};
        }

        for (auto const& [name, l] : largest)
        {
            tuned_setting s = by_section[l.second];
            s.key = name + s.key.substr(l.second.size());
            s.reason = "the value of " + std::to_string(l.first) +
                " workers, for the pool sizes not measured";
            by_section[name] = HPX_MOVE(s);
        }

        for (auto& [name, setting] : by_section)
        {
            auto const it = std::find_if(sections.begin(), sections.end(),
                [&](ini_section const& s) { return s.name == name; });
            if (it != sections.end())
                it->settings.push_back(HPX_MOVE(setting));
            else
                sections.push_back(ini_section{name, {HPX_MOVE(setting)}});
        }
    }
}    // namespace hpx::tuning
