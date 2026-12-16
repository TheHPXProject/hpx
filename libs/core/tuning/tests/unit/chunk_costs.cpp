//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The region times, their fit, the rules and the sections of the chunk area:
// the fit and the rules on made-up region times (so that the values are
// known), the lines a child writes, and a short measurement on the running
// runtime; the same for the chains of continuations.

#include <hpx/init.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tuning.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace tuning = hpx::tuning;

namespace {

    tuning::summary at(double const median)
    {
        tuning::summary s;
        s.count = 5;
        s.min = median * 0.9;
        s.q1 = median * 0.95;
        s.median = median;
        s.q3 = median * 1.05;
        s.p90 = median * 1.08;
        s.max = median * 1.1;
        return s;
    }

    // region times that follow t = r + (indices / n) * o exactly
    void add_times(std::vector<tuning::region_time>& times,
        std::string const& executor, std::size_t const n, double const r,
        double const o)
    {
        for (std::size_t const k : {1, 4, 16})
        {
            times.push_back(tuning::region_time{
                executor, n, n, k * n, at(r + static_cast<double>(k) * o)});
        }
    }

    bool close_to(double const a, double const b)
    {
        return std::abs(a - b) <= 1e-9 * (std::abs(a) + std::abs(b) + 1.0);
    }

    std::vector<tuning::region_time> made_up_times()
    {
        std::vector<tuning::region_time> times;
        add_times(times, "parallel", 16, 10.0, 0.5);
        add_times(times, "fork_join", 16, 4.0, 0.1);
        add_times(times, "parallel", 32, 20.0, 1.0);
        add_times(times, "fork_join", 32, 6.0, 0.1);
        // only one number of indices: not fitted
        times.push_back(
            tuning::region_time{"suspending_fork_join", 16, 16, 16, at(3.0)});
        return times;
    }

    void test_fit()
    {
        std::vector<tuning::chunk_cost> const costs =
            tuning::fit_chunk_costs(made_up_times());
        HPX_TEST_EQ(costs.size(), std::size_t(4));

        HPX_TEST_EQ(costs[1].executor, std::string("fork_join"));
        HPX_TEST_EQ(costs[1].pool_size, std::size_t(16));
        HPX_TEST(close_to(costs[1].region_us, 4.0));
        HPX_TEST(close_to(costs[1].chunk_us, 0.1));
        HPX_TEST(costs[1].residual_us < 1e-9);
        HPX_TEST(close_to(costs[1].time_at_pool_size_us, 4.1));
        HPX_TEST(close_to(costs[1].spread, 0.1));
    }

    // the minimal chunk time of a section's only setting
    double value_of(std::vector<tuning::ini_section> const& sections,
        std::string const& name)
    {
        for (tuning::ini_section const& s : sections)
        {
            if (s.name == name && s.settings.size() == 1)
            {
                HPX_TEST_EQ(s.settings[0].key, name + ".min_chunk_time_us");
                return std::stod(s.settings[0].value);
            }
        }
        HPX_TEST_MSG(false, ("no section " + name).c_str());
        return -1.0;
    }

    void test_rules()
    {
        std::vector<tuning::chunk_cost> const costs =
            tuning::fit_chunk_costs(made_up_times());

        // fitted, 8 chunks per core: parallel at 16 workers costs
        // 0.5 + 10 / 8 = 1.75 us per chunk, so f = 2.5 / 1.75; fork_join
        // costs 0.1 + 4 / 8 = 0.6
        {
            auto const sections = tuning::chunk_sections(
                costs, 2.5, tuning::chunk_rule::fitted, 8);
            HPX_TEST_EQ(sections.size(), std::size_t(6));
            HPX_TEST(std::abs(value_of(sections,
                                  "hpx.task_size_chunk_size.fork_join.16") -
                         2.5 * 0.6 / 1.75) < 0.001);
            HPX_TEST(std::abs(value_of(sections,
                                  "hpx.task_size_chunk_size.parallel.16") -
                         2.5) < 0.001);

            // the section for the pool sizes not measured has the largest
            // pool size's value: 2.5 * (0.1 + 6 / 8) / (1 + 20 / 8)
            HPX_TEST(std::abs(value_of(sections,
                                  "hpx.task_size_chunk_size.fork_join") -
                         2.5 * (0.1 + 6.0 / 8.0) / (1.0 + 20.0 / 8.0)) < 0.001);

            // parallel_executor's settings are the default, the others not
            for (tuning::ini_section const& s : sections)
            {
                bool const parallel =
                    s.name.find(".parallel") != std::string::npos;
                HPX_TEST_EQ(s.settings[0].is_default, parallel);
                HPX_TEST(
                    s.settings[0].reason.find("workers") != std::string::npos);
            }
        }

        // ratio: 2.5 * 4.1 / 10.5 at 16 workers
        {
            auto const sections = tuning::chunk_sections(
                costs, 2.5, tuning::chunk_rule::ratio, 8);
            HPX_TEST(std::abs(value_of(sections,
                                  "hpx.task_size_chunk_size.fork_join.16") -
                         2.5 * 4.1 / 10.5) < 0.001);
        }

        // fewer chunks per core weigh the region cost more: one chunk per
        // core, 2.5 * (0.1 + 4) / (0.5 + 10)
        {
            auto const sections = tuning::chunk_sections(
                costs, 2.5, tuning::chunk_rule::fitted, 1);
            HPX_TEST(std::abs(value_of(sections,
                                  "hpx.task_size_chunk_size.fork_join.16") -
                         2.5 * 4.1 / 10.5) < 0.001);
        }

        // the floor: fork_join on two workers of the 16 costs 8 us per
        // region and 0.1 us per chunk, so its value is at least
        // 0.1 + 8 / 8 = 1.1 us, above the fitted 2.5 * 0.6 / 1.75
        {
            std::vector<tuning::region_time> times = made_up_times();
            for (std::size_t const k : {1, 4, 16})
            {
                times.push_back(tuning::region_time{"fork_join", 16, 2, k * 2,
                    at(8.0 + static_cast<double>(k) * 0.1)});
            }
            auto const sections =
                tuning::chunk_sections(tuning::fit_chunk_costs(times), 2.5,
                    tuning::chunk_rule::fitted, 8);
            HPX_TEST(std::abs(value_of(sections,
                                  "hpx.task_size_chunk_size.fork_join.16") -
                         1.1) < 0.001);
            // the other pool size has no floor
            HPX_TEST(std::abs(value_of(sections,
                                  "hpx.task_size_chunk_size.fork_join.32") -
                         2.5 * (0.1 + 6.0 / 8.0) / (1.0 + 20.0 / 8.0)) < 0.001);
        }

        // no parallel_executor at a pool size: nothing for it
        {
            std::vector<tuning::chunk_cost> only_fork_join;
            for (tuning::chunk_cost const& c : costs)
            {
                if (c.executor == "fork_join")
                    only_fork_join.push_back(c);
            }
            HPX_TEST(tuning::chunk_sections(
                only_fork_join, 2.5, tuning::chunk_rule::fitted, 8)
                    .empty());
        }

        // the costs of more than one core: fork_join at 16 workers costs
        // R(2) = 8 + 8 * 0.1 = 8.8 us on two workers and R(16) = 4 + 8 * 0.1
        // = 4.8 us on all, so it starts at 17.6 us and has no cost per core;
        // parallel at 16 workers costs R(2) = 3 + 8 * 0.5 = 7 us and R(16) =
        // 10 + 8 * 0.5 = 14 us, 0.5 us per further worker
        {
            std::vector<tuning::region_time> times = made_up_times();
            for (std::size_t const k : {1, 4, 16})
            {
                times.push_back(tuning::region_time{"fork_join", 16, 2, k * 2,
                    at(8.0 + static_cast<double>(k) * 0.1)});
                times.push_back(tuning::region_time{"parallel", 16, 2, k * 2,
                    at(3.0 + static_cast<double>(k) * 0.5)});
            }
            std::vector<tuning::chunk_cost> const fitted =
                tuning::fit_chunk_costs(times);
            auto sections = tuning::chunk_sections(
                fitted, 2.5, tuning::chunk_rule::fitted, 8);
            tuning::add_chunking_cost_settings(sections, fitted, 8);

            auto const setting = [&](std::string const& section,
                                     std::string const& key) {
                for (tuning::ini_section const& s : sections)
                {
                    if (s.name != section)
                        continue;
                    for (tuning::tuned_setting const& t : s.settings)
                    {
                        if (t.key == section + "." + key)
                            return std::stod(t.value);
                    }
                }
                return -1.0;
            };
            std::string const fj = "hpx.task_size_chunk_size.fork_join.16";
            std::string const p = "hpx.task_size_chunk_size.parallel.16";
            HPX_TEST(std::abs(setting(fj, "start_cost_ns") - 17600.0) < 1.0);
            HPX_TEST(setting(fj, "core_cost_ns") < 0.0);
            HPX_TEST(std::abs(setting(p, "start_cost_ns") - 14000.0) < 1.0);
            HPX_TEST(std::abs(setting(p, "core_cost_ns") - 500.0) < 1.0);
            // the pool size without the costs on two workers gets none, the
            // section for all pool sizes those of the largest that has them
            HPX_TEST(setting("hpx.task_size_chunk_size.parallel.32",
                         "start_cost_ns") < 0.0);
            HPX_TEST(std::abs(setting("hpx.task_size_chunk_size.parallel",
                                  "core_cost_ns") -
                         500.0) < 1.0);
            // fork_join has no defaults of its own: without a cost of a
            // core, it takes the global one
            HPX_TEST(setting("hpx.task_size_chunk_size.fork_join",
                         "core_cost_ns") < 0.0);
        }

        // the suspending fork-join executors lose the defaults of their kind
        // with the minimal run time written for them, so the section for all
        // pool sizes gets those it doesn't measure: at 16 workers R(2) = 8.8
        // us and R(16) = 4.8 us give a start cost of 17.6 us and no cost of a
        // core (the default of the kind); with only 2 workers measured,
        // neither (both defaults of the kind)
        {
            namespace ex = hpx::execution::experimental;
            auto const defaults = ex::detail::get_kind_default_chunking_costs(
                "suspending_fork_join");
            HPX_TEST(defaults.core_cost.count() > 0);
            HPX_TEST(defaults.start_cost.count() > 0);
            // the parallel_executor's kind has costs of its own too, the
            // fork_join_executor's none
            HPX_TEST(ex::detail::get_kind_default_chunking_costs("parallel")
                         .core_cost.count() > 0);
            HPX_TEST_EQ(ex::detail::get_kind_default_chunking_costs("fork_join")
                            .core_cost.count(),
                std::chrono::nanoseconds::rep(0));

            std::string const sfj =
                "hpx.task_size_chunk_size.suspending_fork_join";
            auto const setting =
                [](std::vector<tuning::ini_section> const& sections,
                    std::string const& section, std::string const& key) {
                    for (tuning::ini_section const& s : sections)
                    {
                        if (s.name != section)
                            continue;
                        for (tuning::tuned_setting const& t : s.settings)
                        {
                            if (t.key == section + "." + key)
                                return std::stod(t.value);
                        }
                    }
                    return -1.0;
                };

            // the minimal run times are relative to parallel's
            std::vector<tuning::region_time> times;
            add_times(times, "parallel", 16, 10.0, 0.5);
            add_times(times, "suspending_fork_join", 16, 4.0, 0.1);
            for (std::size_t const k : {1, 4, 16})
            {
                times.push_back(tuning::region_time{"suspending_fork_join", 16,
                    2, k * 2, at(8.0 + static_cast<double>(k) * 0.1)});
            }
            std::vector<tuning::chunk_cost> fitted =
                tuning::fit_chunk_costs(times);
            auto sections = tuning::chunk_sections(
                fitted, 2.5, tuning::chunk_rule::fitted, 8);
            tuning::add_chunking_cost_settings(sections, fitted, 8);
            HPX_TEST(std::abs(setting(sections, sfj, "start_cost_ns") -
                         17600.0) < 1.0);
            HPX_TEST(
                std::abs(setting(sections, sfj, "core_cost_ns") -
                    static_cast<double>(defaults.core_cost.count())) < 0.5);

            std::vector<tuning::region_time> two_workers;
            add_times(two_workers, "parallel", 2, 10.0, 0.5);
            add_times(two_workers, "suspending_fork_join", 2, 4.0, 0.1);
            fitted = tuning::fit_chunk_costs(two_workers);
            sections = tuning::chunk_sections(
                fitted, 2.5, tuning::chunk_rule::fitted, 8);
            tuning::add_chunking_cost_settings(sections, fitted, 8);
            HPX_TEST(
                std::abs(setting(sections, sfj, "start_cost_ns") -
                    static_cast<double>(defaults.start_cost.count())) < 0.5);
            HPX_TEST(
                std::abs(setting(sections, sfj, "core_cost_ns") -
                    static_cast<double>(defaults.core_cost.count())) < 0.5);
        }

        HPX_TEST(tuning::chunk_rule_from_string("fitted") ==
            tuning::chunk_rule::fitted);
        HPX_TEST(tuning::chunk_rule_from_string("ratio") ==
            tuning::chunk_rule::ratio);
        HPX_TEST(!tuning::chunk_rule_from_string("other"));
        HPX_TEST_EQ(std::string(tuning::to_string(tuning::chunk_rule::ratio)),
            std::string("ratio"));
    }

    void test_lines()
    {
        tuning::region_time const time{"fork_join", 16, 2, 64, at(5.25)};
        std::optional<tuning::region_time> const back =
            tuning::from_line(tuning::to_line(time));
        HPX_TEST(back.has_value());
        HPX_TEST_EQ(back->executor, time.executor);
        HPX_TEST_EQ(back->pool_size, time.pool_size);
        HPX_TEST_EQ(back->cores, time.cores);
        HPX_TEST_EQ(back->indices, time.indices);
        HPX_TEST_EQ(back->time_us.count, time.time_us.count);
        HPX_TEST(close_to(back->time_us.median, time.time_us.median));
        HPX_TEST(close_to(back->time_us.q3, time.time_us.q3));

        HPX_TEST(!tuning::from_line(""));
        HPX_TEST(!tuning::from_line("fork_join 16 2 64"));
        HPX_TEST(!tuning::from_line(tuning::to_line(time) + " more"));
    }

    // the median of several runs: per executor, pool size and number of
    // indices, the run in the middle by its median
    void test_median_of_runs()
    {
        std::vector<tuning::region_time> times;
        for (double const median : {5.0, 9.0, 6.0})
        {
            times.push_back(
                tuning::region_time{"fork_join", 16, 16, 16, at(median)});
            times.push_back(
                tuning::region_time{"fork_join", 16, 16, 64, at(2.0 * median)});
        }
        // a second executor with an even number of runs: the lower middle
        times.push_back(tuning::region_time{"parallel", 16, 16, 16, at(12.0)});
        times.push_back(tuning::region_time{"parallel", 16, 16, 16, at(10.0)});

        std::vector<tuning::region_time> const combined =
            tuning::median_of_runs(times);
        HPX_TEST_EQ(combined.size(), std::size_t(3));

        HPX_TEST_EQ(combined[0].executor, std::string("fork_join"));
        HPX_TEST_EQ(combined[0].indices, std::size_t(16));
        HPX_TEST(close_to(combined[0].time_us.median, 6.0));
        // the whole summary of that run, not a mix of the runs
        HPX_TEST(close_to(combined[0].time_us.q3, 6.0 * 1.05));

        HPX_TEST_EQ(combined[1].indices, std::size_t(64));
        HPX_TEST(close_to(combined[1].time_us.median, 12.0));

        HPX_TEST_EQ(combined[2].executor, std::string("parallel"));
        HPX_TEST(close_to(combined[2].time_us.median, 10.0));

        // one run: unchanged
        std::vector<tuning::region_time> const one(
            times.begin(), times.begin() + 2);
        HPX_TEST_EQ(tuning::median_of_runs(one).size(), std::size_t(2));
        HPX_TEST(tuning::median_of_runs({}).empty());
    }

    // a short measurement: every executor, both numbers of indices
    void test_measure()
    {
        tuning::chunk_cost_options options;
        options.regions = 5;
        options.repeats = 3;
        options.multiples = {1, 2};

        std::vector<tuning::region_time> const times =
            tuning::measure_region_times(options);
        // the whole pool, and one and two workers if the pool is larger
        std::size_t const pool_size = times.empty() ? 0 : times[0].pool_size;
        std::size_t const widths =
            1 + (pool_size > 1 ? 1 : 0) + (pool_size > 2 ? 1 : 0);
        HPX_TEST_EQ(times.size(),
            tuning::chunk_executors().size() * widths * std::size_t(2));
        for (tuning::region_time const& t : times)
        {
            HPX_TEST(t.pool_size > 0);
            HPX_TEST(t.cores == t.pool_size || t.cores == 1 || t.cores == 2);
            HPX_TEST(t.indices == t.cores || t.indices == 2 * t.cores);
            HPX_TEST_EQ(t.time_us.count, std::size_t(3));
            // a short region on one core can end within one tick of the
            // clock (0.1 us on Windows), measured as 0
            HPX_TEST(t.time_us.median >= 0.0);
        }
        HPX_TEST_EQ(tuning::fit_chunk_costs(times).size(),
            tuning::chunk_executors().size() * widths);
    }

    // chain times that follow t = c + length * h exactly
    void add_chains(std::vector<tuning::continuation_time>& times,
        std::string const& executor, std::size_t const pool_size,
        double const c, double const h)
    {
        for (std::size_t const length : {8, 32, 64})
        {
            times.push_back(tuning::continuation_time{executor, pool_size,
                length, at(c + static_cast<double>(length) * h)});
        }
    }

    void test_continuations()
    {
        // the lines, and a region time's line is no chain's and the other
        // way around
        tuning::continuation_time const t{"fork_join", 16, 32, at(64.5)};
        std::string const line = tuning::to_line(t);
        auto const back = tuning::continuation_from_line(line);
        HPX_TEST(back.has_value());
        if (back)
        {
            HPX_TEST_EQ(back->executor, t.executor);
            HPX_TEST_EQ(back->pool_size, t.pool_size);
            HPX_TEST_EQ(back->length, t.length);
            HPX_TEST_EQ(back->time_us.count, t.time_us.count);
            HPX_TEST(close_to(back->time_us.median, 64.5));
            HPX_TEST(close_to(back->time_us.q3, t.time_us.q3));
        }
        HPX_TEST(!tuning::from_line(line).has_value());
        HPX_TEST(!tuning::continuation_from_line(
            tuning::to_line(tuning::region_time{"parallel", 4, 4, 16, at(3.0)}))
                .has_value());
        HPX_TEST(!tuning::continuation_from_line(line + " 1").has_value());
        HPX_TEST(!tuning::continuation_from_line("continuation parallel 4")
                .has_value());

        // the median of three runs: the run of the middle median
        std::vector<tuning::continuation_time> const runs = {
            {"parallel", 4, 8, at(30.0)}, {"parallel", 4, 8, at(10.0)},
            {"parallel", 4, 8, at(20.0)}, {"parallel", 4, 32, at(50.0)}};
        auto const combined = tuning::median_of_continuation_runs(runs);
        HPX_TEST_EQ(combined.size(), std::size_t(2));
        if (combined.size() == 2)
        {
            HPX_TEST_EQ(combined[0].length, std::size_t(8));
            HPX_TEST(close_to(combined[0].time_us.median, 20.0));
            HPX_TEST_EQ(combined[1].length, std::size_t(32));
        }

        // the fit: 2 us per continuation, 5 us per chain on 4 workers; 30
        // us on 32 workers; a single length gives no fit, and a cost of
        // zero no setting
        std::vector<tuning::continuation_time> times;
        add_chains(times, "parallel", 4, 5.0, 2.0);
        add_chains(times, "parallel", 32, 3.0, 30.0);
        add_chains(times, "suspending_fork_join", 32, 4.0, 0.0);
        times.push_back(
            tuning::continuation_time{"fork_join", 32, 8, at(12.0)});
        auto const costs = tuning::fit_continuation_costs(times);
        HPX_TEST_EQ(costs.size(), std::size_t(3));
        if (costs.size() == 3)
        {
            HPX_TEST_EQ(costs[0].executor, std::string("parallel"));
            HPX_TEST_EQ(costs[0].pool_size, std::size_t(4));
            HPX_TEST(close_to(costs[0].continuation_us, 2.0));
            HPX_TEST(close_to(costs[0].chain_us, 5.0));
            HPX_TEST(costs[0].residual_us < 1e-9);
            HPX_TEST(close_to(costs[1].continuation_us, 30.0));
            HPX_TEST(close_to(costs[2].continuation_us, 0.0));
        }

        // the settings: into the existing sections of the pool sizes, and
        // the largest pool size's value into a new section of the executor
        std::vector<tuning::ini_section> sections = {
            {"hpx.task_size_chunk_size.parallel.4",
                {{"hpx.task_size_chunk_size.parallel.4.min_chunk_time_us",
                    "2.50", "", true}}}};
        tuning::add_continuation_cost_settings(sections, costs);
        auto const value = [&](std::string const& key) {
            for (tuning::ini_section const& section : sections)
                for (tuning::tuned_setting const& setting : section.settings)
                    if (setting.key == key)
                        return std::stod(setting.value);
            return -1.0;
        };
        HPX_TEST_EQ(sections.size(), std::size_t(3));
        HPX_TEST(sections.empty() || sections[0].settings.size() == 2);
        HPX_TEST(close_to(value("hpx.task_size_chunk_size.parallel.4."
                                "continuation_cost_ns"),
            2000.0));
        HPX_TEST(close_to(value("hpx.task_size_chunk_size.parallel.32."
                                "continuation_cost_ns"),
            30000.0));
        HPX_TEST(close_to(
            value("hpx.task_size_chunk_size.parallel.continuation_cost_ns"),
            30000.0));
        HPX_TEST(value("hpx.task_size_chunk_size.suspending_fork_join.32."
                       "continuation_cost_ns") < 0.0);
    }

    // a short measurement of the chains on the running runtime
    void test_measure_continuations()
    {
        tuning::continuation_options options;
        options.chains = 2;
        options.repeats = 3;
        options.lengths = {2, 4};

        std::vector<tuning::continuation_time> const times =
            tuning::measure_continuation_times(options);
        for (std::string const& executor : tuning::chunk_executors())
        {
            HPX_TEST(std::any_of(times.begin(), times.end(),
                [&](auto const& t) { return t.executor == executor; }));
        }
        HPX_TEST_EQ(times.size() % 2, std::size_t(0));
        for (tuning::continuation_time const& t : times)
        {
            HPX_TEST(t.pool_size > 0);
            HPX_TEST(t.length == 2 || t.length == 4);
            HPX_TEST_EQ(t.time_us.count, std::size_t(3));
            // a short chain on one core can end within one tick of the
            // clock (0.1 us on Windows), measured as 0
            HPX_TEST(t.time_us.median >= 0.0);
        }
        HPX_TEST_EQ(
            tuning::fit_continuation_costs(times).size(), times.size() / 2);
    }

    int hpx_main()
    {
        test_measure();
        test_measure_continuations();
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    test_fit();
    test_rules();
    test_lines();
    test_median_of_runs();
    test_continuations();

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
