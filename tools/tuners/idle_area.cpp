//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tuning.hpp>
#include <hpx/thread.hpp>

#include "area.hpp"
#include "child.hpp"
#include "idle_area.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace po = hpx::program_options;
namespace tuning = hpx::tuning;

namespace hpx_tune {

    namespace {

        // a configuration given as <scheduler>[:<tuner>]
        struct configuration
        {
            std::string scheduler;
            std::string tuner;
        };

        // the schedulers whose tuner is named in their rows; all other
        // schedulers' rows have the tuner "none" (see #8259)
        bool is_tuned_scheduler(std::string const& name)
        {
            return name == "local-priority-tuned-fifo" ||
                name == "local-workrequesting-tuned-fifo";
        }

        // The tuner the runtime gives the tuned schedulers where none is
        // configured: hpx.scheduler_tuner's default,
        // ${HPX_SCHEDULER_TUNER:static}. This process starts no runtime, so
        // it reads the environment as the runtime's defaults do; the
        // children inherit it.
        std::string default_tuner()
        {
            char const* const env = std::getenv("HPX_SCHEDULER_TUNER");
            return env != nullptr && *env != '\0' ? std::string(env) :
                                                    std::string("static");
        }

        // <scheduler>[:<tuner>]: a tuned scheduler without a tuner gets the
        // runtime's default tuner, so that its rows are named for the tuner
        // its pools run (a row of the tuner "none" is never read for it);
        // another scheduler can't have one, as its rows are read for "none"
        // only
        configuration parse_configuration(std::string const& text)
        {
            auto const colon = text.find(':');
            configuration c = colon == std::string::npos ?
                configuration{text, ""} :
                configuration{text.substr(0, colon), text.substr(colon + 1)};
            if (is_tuned_scheduler(c.scheduler))
            {
                if (c.tuner.empty())
                    c.tuner = default_tuner();
            }
            else if (!c.tuner.empty())
            {
                throw std::invalid_argument("hpx_tune: --configuration " +
                    text +
                    ": only local-priority-tuned-fifo and "
                    "local-workrequesting-tuned-fifo have a tuner; the "
                    "runtime never reads the rows of another scheduler's "
                    "tuner");
            }
            return c;
        }

        // the configuration as given: <scheduler>[:<tuner>]
        std::string name_of(configuration const& c)
        {
            return c.tuner.empty() ? c.scheduler : c.scheduler + ":" + c.tuner;
        }

        // the fingerprint's entry of the timer resolution the idle settings
        // were measured under
        char const* const timer_resolution_key = "idle_timer_resolution_us";

        // a measurement with about three significant digits: 15626, 55.2,
        // 1.31
        std::string number(double const value)
        {
            double const magnitude = value < 0 ? -value : value;
            int const decimals = magnitude >= 100.0 ? 0 :
                magnitude >= 10.0                   ? 1 :
                                                      2;
            std::ostringstream os;
            os << std::fixed << std::setprecision(decimals) << value;
            return os.str();
        }

        std::string describe(tuning::summary const& s, char const* unit)
        {
            return number(s.median) + " " + unit + " (quartiles " +
                number(s.q1) + " to " + number(s.q3) + ")";
        }

        // The cap the children of phase 3 run with, in microseconds. A
        // process can fall into a state in which most workers stay awake and
        // the rounds run several times slower; which state it falls into
        // depends on where its data lands, so children of the same program
        // all land in the same one. A cap keeps that state from forming: the
        // workers step back after a short run, so few of them are awake at a
        // time. The children measure under this cap, short enough for that,
        // a tenth of HPX's default longest backoff step, and long enough for
        // runs of many rounds; the cap's own measurement gives each worker's
        // rate of rounds, from which the time of a full run follows.
        char const* const measuring_cap = "100";

        // Without that cap a pool with a slower state falls into it, and its
        // runs show it: the children that check whether the pool has one run
        // under a cap that never cuts a run (HPX measures the runs only with
        // a cap set).
        char const* const uncapped = "1000000000";

        // the rounds of a full run of fast idle rounds before a backoff step
        // (each empty round adds 1/1024 of hpx.max_idle_loop_count)
        constexpr double rounds_per_run = 1024.0;

        // what phase 3 found for one configuration and pool size
        struct cap_measurement
        {
            configuration config;
            std::size_t pool_size = 0;
            // per child, the time of a full run of each worker that measured
            // runs, in microseconds: rounds_per_run at the worker's rate
            std::vector<std::vector<double>> run_us;
            // the same for the children run without a cap
            std::vector<std::vector<double>> uncapped_run_us;
            tuning::idle_cap cap;
        };

        // Phase 3 for one configuration and pool size: the given number of
        // children, one after the other, each running the pool (one worker
        // per core) in fast idle mode under the given cap with the burst
        // workload of the child (measure_fast_idle_runs below) and reporting
        // each worker's runs, their rounds and their time.
        std::vector<std::vector<double>> measure_runs(configuration const& c,
            std::size_t const pool_size, std::size_t const pu_step,
            std::size_t const runs, char const* const cap)
        {
            std::vector<std::string> args = {
                "--hpx:threads=" + std::to_string(pool_size),
                "--hpx:pu-step=" + std::to_string(pu_step),
                "--hpx:queuing=" + c.scheduler,
                std::string("--hpx:ini=hpx.fast_idle_cap_time=") + cap,
                "--idle-measure"};
            if (!c.tuner.empty())
                args.push_back("--hpx:ini=hpx.scheduler_tuner=" + c.tuner);

            std::vector<std::vector<double>> result;
            for (std::size_t run = 0; run != runs; ++run)
            {
                std::vector<double> workers;
                for (std::string const& line : run_child("idle", args))
                {
                    // runs <worker> <count> <rounds> <time in ns>
                    std::istringstream in(line);
                    std::string tag;
                    std::size_t worker = 0;
                    std::int64_t count = 0, rounds = 0, time_ns = 0;
                    if (in >> tag >> worker >> count >> rounds >> time_ns &&
                        tag == "runs" && count > 0 && rounds > 0)
                    {
                        workers.push_back(rounds_per_run *
                            static_cast<double>(time_ns) /
                            static_cast<double>(rounds) / 1000.0);
                    }
                }
                result.push_back(HPX_MOVE(workers));
            }
            return result;
        }

        std::string to_json(std::vector<std::vector<double>> const& run_us)
        {
            std::vector<std::string> children;
            for (std::vector<double> const& workers : run_us)
            {
                children.push_back(tuning::json_object({
                    {"workers_with_runs", std::to_string(workers.size())},
                    {"run_us", tuning::to_json(tuning::summarize(workers))},
                }));
            }
            return tuning::json_array(children);
        }

        std::string to_json(cap_measurement const& m)
        {
            return tuning::json_object({
                {"scheduler", tuning::json_string(m.config.scheduler)},
                {"tuner",
                    tuning::json_string(
                        m.config.tuner.empty() ? "none" : m.config.tuner)},
                {"pool_size", std::to_string(m.pool_size)},
                {"children", to_json(m.run_us)},
                {"low_child",
                    m.cap.low_child == m.run_us.size() ?
                        std::string("null") :
                        std::to_string(m.cap.low_child)},
                {"other_state", std::to_string(m.cap.other_state)},
                {"uncapped_children", to_json(m.uncapped_run_us)},
                {"slower_state", std::to_string(m.cap.slower_state)},
                {"setting", tuning::to_json(m.cap.setting)},
            });
        }

        // the idle area's part of the report: what it tuned for, every
        // measurement and the settings with their reasons
        std::string report(std::vector<configuration> const& configurations,
            std::vector<std::size_t> const& pool_sizes,
            tuning::summary const& clock, tuning::summary const& spin,
            tuning::idle_measurements const& measured,
            double const timer_resolution_after_us,
            std::vector<tuning::tuned_setting> const& settings,
            std::vector<cap_measurement> const& caps)
        {
            std::vector<std::string> tuned_for;
            for (configuration const& c : configurations)
            {
                // the tuner as the section names it ("none" for none)
                tuned_for.push_back(tuning::json_object({
                    {"scheduler", tuning::json_string(c.scheduler)},
                    {"tuner",
                        tuning::json_string(
                            c.tuner.empty() ? "none" : c.tuner)},
                }));
            }
            // the pool sizes asked for, empty for pools of any size
            std::vector<std::string> sizes;
            for (std::size_t const size : pool_sizes)
            {
                if (size != tuning::any_pool_size)
                    sizes.push_back(std::to_string(size));
            }
            std::vector<std::string> timed_waits;
            for (tuning::timed_wait const& w : measured.timed_waits)
            {
                timed_waits.push_back(tuning::json_object({
                    {"requested_us", tuning::json_number(w.requested_us)},
                    {"actual_us", tuning::to_json(w.actual_us)},
                }));
            }
            std::vector<std::string> chosen;
            for (tuning::tuned_setting const& s : settings)
                chosen.push_back(tuning::to_json(s));
            std::vector<std::string> fast_idle_caps;
            for (cap_measurement const& m : caps)
                fast_idle_caps.push_back(to_json(m));

            return tuning::json_object({
                {"configurations", tuning::json_array(tuned_for)},
                {"pool_sizes", tuning::json_array(sizes)},
                {"clock_read_ns", tuning::to_json(clock)},
                {"spin_rate_rounds_per_us", tuning::to_json(spin)},
                {"timed_waits", tuning::json_array(timed_waits)},
                // 0: not known on this system
                {"timer_resolution_us",
                    tuning::json_object({
                        {"before",
                            tuning::json_number(measured.timer_resolution_us)},
                        {"after",
                            tuning::json_number(timer_resolution_after_us)},
                    })},
                {"wake_up",
                    tuning::json_object({
                        {"asleep_us", tuning::to_json(measured.wake.asleep_us)},
                        {"spinning_us",
                            tuning::to_json(measured.wake.spinning_us)},
                    })},
                // the kernel's times with spinning neighbours, and the
                // slowdowns (-1: not measured), for adaptive-spin's
                // spin_weight
                {"spin_cost",
                    tuning::json_object({
                        {"alone_ms", tuning::to_json(measured.spin.alone_ms)},
                        {"neighbour_ms",
                            tuning::to_json(measured.spin.neighbour_ms)},
                        {"all_others_ms",
                            tuning::to_json(measured.spin.all_others_ms)},
                        {"sibling_ms",
                            tuning::to_json(measured.spin.sibling_ms)},
                        {"neighbour",
                            tuning::json_number(measured.spin.neighbour)},
                        {"all_others",
                            tuning::json_number(measured.spin.all_others)},
                        {"sibling", tuning::json_number(measured.spin.sibling)},
                        {"neighbour_p",
                            tuning::json_number(measured.spin.neighbour_p)},
                        {"all_others_p",
                            tuning::json_number(measured.spin.all_others_p)},
                        {"sibling_p",
                            tuning::json_number(measured.spin.sibling_p)},
                        {"spinning_cores",
                            tuning::json_number(static_cast<double>(
                                measured.spin.spinning_cores))},
                    })},
                {"settings", tuning::json_array(chosen)},
                {"fast_idle_caps", tuning::json_array(fast_idle_caps)},
            });
        }
    }    // namespace

    po::options_description idle_options()
    {
        po::options_description desc("Options of the idle area (--idle)");
        // clang-format off
        desc.add_options()
            ("configuration,c", po::value<std::vector<std::string>>(),
                "a scheduler and its tuner as <scheduler>[:<tuner>], as "
                "--hpx:queuing and hpx.scheduler_tuner name them; only "
                "local-priority-tuned-fifo and local-workrequesting-tuned-fifo "
                "have a tuner, by default the runtime's (HPX_SCHEDULER_TUNER, "
                "else static); may be given more than once (default: "
                "local-priority-fifo)")
            ("pool-size,p", po::value<std::vector<std::size_t>>(),
                "a pool size in workers to measure the cap of the fast idle "
                "rounds for; may be given more than once (default: the "
                "machine's whole NUMA domains, sockets and cores)")
            ("idle-runs", po::value<std::size_t>()->default_value(5),
                "the children per configuration and pool size that measure "
                "the runs of fast idle rounds for hpx.fast_idle_cap_time; "
                "the one with the shortest runs gives the cap (0: no cap "
                "measured)")
            ("idle-uncapped-runs", po::value<std::size_t>()->default_value(2),
                "the children per configuration and pool size run without a "
                "cap, to see whether the pool has a slower state; the cap is "
                "written only if one of them is in it (0: the cap is written "
                "without checking)")
            ("check-ini", po::value<std::vector<std::string>>(),
                "with --check, for tests: a setting the children get with "
                "--hpx:ini, so that they run with another value than the "
                "file says; may be given more than once");
        // clang-format on
        return desc;
    }

    // The backoff settings don't depend on the scheduler or the pool size, so
    // they go to one row per configuration for pools of any size (a pool of
    // half a NUMA domain gets them as well as a whole one). The cap of the
    // fast idle rounds is measured per configuration and pool size (phase
    // 3): for the sizes of --pool-size, else for the machine's whole
    // domains. A row of a pool size holds only what differs from the row for
    // any size, which the runtime falls back to: the cap goes to the row for
    // any size where two or more sizes agree on it, else to a row of each
    // size, with nothing else in it.
    area_result tune_idle(area_context const& context)
    {
        po::variables_map const& vm = context.vm;
        tuning::microbenchmark_options const& options = context.options;
        bool const verbose = context.verbose;

        std::vector<std::size_t> pool_sizes = {tuning::any_pool_size};
        if (vm.count("pool-size"))
            pool_sizes = vm["pool-size"].as<std::vector<std::size_t>>();

        std::vector<configuration> configurations;
        if (vm.count("configuration"))
        {
            for (auto const& c :
                vm["configuration"].as<std::vector<std::string>>())
            {
                configurations.push_back(parse_configuration(c));
            }
        }
        else
        {
            configurations.push_back(configuration{"local-priority-fifo", ""});
        }

        // phase 2: the measurements without a runtime
        tuning::summary const clock = tuning::measure_clock_read(options);
        tuning::summary const spin = tuning::measure_spin_rate(options);
        tuning::idle_measurements measured;
        measured.timer_resolution_us = tuning::timer_resolution_us();
        measured.timed_waits = tuning::measure_timed_waits(1024.0, options);
        measured.wake = tuning::measure_wake_cost(options);
        double const timer_resolution_after_us = tuning::timer_resolution_us();

        // what spinning takes from busy cores, for a tuner that weighs it
        // (adaptive-spin's spin_weight); a few seconds, so only if asked for
        bool const weigh_spin = std::any_of(configurations.begin(),
            configurations.end(),
            [](configuration const& c) { return c.tuner == "adaptive-spin"; });
        if (weigh_spin)
        {
            measured.spin = tuning::measure_spin_cost(
                hpx::threads::get_topology(), options);
        }

        // the timer the waits were measured under, for information: it
        // changes with the other processes (Windows), so --check reports a
        // different one and never fails on it
        if (measured.timer_resolution_us > 0.0)
        {
            context.fingerprint.add(
                timer_resolution_key, number(measured.timer_resolution_us));
        }
        if (timer_resolution_after_us != measured.timer_resolution_us)
        {
            std::cout << "idle: the timer resolution changed during the "
                         "measurements, from "
                      << number(measured.timer_resolution_us) << " to "
                      << number(timer_resolution_after_us) << " us\n";
        }

        if (verbose)
        {
            std::cout << "clock read: " << describe(clock, "ns") << "\n"
                      << "spin rate: " << describe(spin, "rounds/us") << "\n";
            for (tuning::timed_wait const& w : measured.timed_waits)
            {
                std::cout << "timed wait of " << number(w.requested_us)
                          << " us: " << describe(w.actual_us, "us") << "\n";
            }
            std::cout << "wake up, asleep: "
                      << describe(measured.wake.asleep_us, "us")
                      << "\nwake up, spinning: "
                      << describe(measured.wake.spinning_us, "us") << "\n";
            if (weigh_spin)
            {
                tuning::spin_cost const& c = measured.spin;
                std::cout << "kernel alone: " << describe(c.alone_ms, "ms")
                          << "\nkernel, a neighbouring core spinning: "
                          << describe(c.neighbour_ms, "ms") << "\nkernel, "
                          << c.spinning_cores << " other cores spinning: "
                          << describe(c.all_others_ms, "ms")
                          << "\nkernel, its SMT sibling spinning: "
                          << describe(c.sibling_ms, "ms") << "\n";
            }
        }

        // phase 3: the runs of fast idle rounds of running pools, in
        // children, and the cap from them (phase 4's rule for it)
        std::size_t const runs = vm["idle-runs"].as<std::size_t>();
        std::size_t const uncapped_runs =
            vm["idle-uncapped-runs"].as<std::size_t>();
        tuning::machine_description const& machine = context.machine;
        std::size_t const pu_step = machine.cores == 0 ?
            1 :
            (std::max) (std::size_t(1), machine.pus / machine.cores);
        std::vector<std::size_t> cap_sizes;
        for (std::size_t const size :
            vm.count("pool-size") ? pool_sizes : machine.pool_sizes)
        {
            if (size != tuning::any_pool_size && size <= machine.cores)
                cap_sizes.push_back(size);
        }
        std::vector<cap_measurement> caps;
        if (runs != 0)
        {
            for (configuration const& c : configurations)
            {
                for (std::size_t const size : cap_sizes)
                {
                    cap_measurement m{c, size,
                        measure_runs(c, size, pu_step, runs, measuring_cap),
                        measure_runs(c, size, pu_step, uncapped_runs, uncapped),
                        {}};
                    m.cap =
                        tuning::derive_idle_cap(m.run_us, m.uncapped_run_us);
                    if (verbose)
                    {
                        for (std::size_t i = 0; i != m.run_us.size(); ++i)
                        {
                            std::cout
                                << "fast idle runs, " << name_of(c) << ", "
                                << size << " workers, child " << i << ": p90 "
                                << number(m.cap.child_p90_us[i]) << " us over "
                                << m.run_us[i].size() << " workers\n";
                        }
                        for (std::size_t i = 0;
                            i != m.cap.uncapped_p90_us.size(); ++i)
                        {
                            std::cout << "fast idle runs without a cap, "
                                      << name_of(c) << ", " << size
                                      << " workers, child " << i << ": p90 "
                                      << number(m.cap.uncapped_p90_us[i])
                                      << " us over "
                                      << m.uncapped_run_us[i].size()
                                      << " workers\n";
                        }
                    }
                    caps.push_back(HPX_MOVE(m));
                }
            }
        }

        // phase 4: the rules
        std::vector<tuning::tuned_setting> const settings =
            tuning::derive_idle_settings(measured);

        std::vector<tuning::tuning_row> rows;
        // the tuners' settings by configuration, for the output
        std::vector<std::pair<std::string, tuning::tuned_setting>>
            tuner_settings;
        for (configuration const& c : configurations)
        {
            tuning::tuning_row any_size{
                c.scheduler, c.tuner, tuning::any_pool_size, settings};

            // the tuner's own settings (adaptive-spin: the wake cost and
            // the spin weight)
            for (tuning::tuned_setting& s :
                tuning::derive_tuner_settings(measured, c.tuner))
            {
                tuner_settings.emplace_back(name_of(c), s);
                any_size.settings.push_back(HPX_MOVE(s));
            }

            // the rows of the sizes the cap was measured for, the cap alone
            std::vector<tuning::tuning_row> by_size;
            for (cap_measurement const& m : caps)
            {
                if (m.config.scheduler == c.scheduler &&
                    m.config.tuner == c.tuner)
                {
                    by_size.push_back(tuning::tuning_row{
                        c.scheduler, c.tuner, m.pool_size, {m.cap.setting}});
                }
            }

            // a cap two or more sizes agree on goes to the row for any size,
            // with the reasons of all of them
            bool const agree = by_size.size() > 1 &&
                std::all_of(by_size.begin(), by_size.end(),
                    [&](tuning::tuning_row const& r) {
                        return r.settings.front().value ==
                            by_size.front().settings.front().value;
                    });
            if (agree)
            {
                tuning::tuned_setting cap = by_size.front().settings.front();
                cap.reason = "the same for every pool size measured";
                for (tuning::tuning_row const& r : by_size)
                {
                    cap.reason += "; " + std::to_string(r.pool_size) +
                        " workers: " + r.settings.front().reason;
                }
                any_size.settings.push_back(HPX_MOVE(cap));
                by_size.clear();
            }

            rows.push_back(HPX_MOVE(any_size));
            rows.insert(rows.end(), std::make_move_iterator(by_size.begin()),
                std::make_move_iterator(by_size.end()));
        }

        std::cout << "idle: " << rows.size() << " sections ("
                  << configurations.size() << " configurations, the cap for "
                  << cap_sizes.size() << " pool sizes)\n";
        for (tuning::tuned_setting const& s : settings)
        {
            std::cout << "  " << s.key << " = " << s.value << " (" << s.reason
                      << (s.is_default ? ", HPX's default" : "") << ")\n";
        }
        for (auto const& [name, s] : tuner_settings)
        {
            std::cout << "  " << name << ": " << s.key << " = " << s.value
                      << " (" << s.reason << ")\n";
        }
        for (cap_measurement const& m : caps)
        {
            tuning::tuned_setting const& s = m.cap.setting;
            std::cout << "  " << name_of(m.config) << ", " << m.pool_size
                      << " workers: " << s.key << " = " << s.value << " ("
                      << s.reason << (s.is_default ? ", HPX's default" : "")
                      << ")\n";
        }

        return area_result{tuning::to_sections(rows),
            {"idle: clock read " + describe(clock, "ns"),
                "idle: spin rate " + describe(spin, "rounds/us")},
            report(configurations, pool_sizes, clock, spin, measured,
                timer_resolution_after_us, settings, caps)};
    }
}    // namespace hpx_tune

namespace hpx_tune {

    namespace {

        char const* const longest_key = "max_idle_backoff_time";
        char const* const spin_key = "min_idle_backoff_time";
        char const* const cap_key = "fast_idle_cap_time";
        char const* const rounds_scale_key = "idle_backoff_rounds_scale";
        char const* const wake_cost_key = "wake_cost";

        // The plain settings the children of the check run with: values the
        // tool doesn't write (it writes a longest step of whole milliseconds,
        // a spin of at least the shortest sleep and a cap of whole
        // microseconds), so that a value read back shows where it came from.
        constexpr double plain_longest = 777.0;
        constexpr double plain_spin = 33.0;
        constexpr double plain_cap = 7.5;
        // and for the tuned schedulers: the starting scale of the rounds and
        // the tuner's wake cost
        constexpr double plain_rounds_scale = 0.75;
        constexpr double plain_wake_cost = 3.3;

        // one row of the file: its settings that the runtime takes, that is
        // those that are a number and not negative (as the lookup reads
        // them), missing otherwise
        struct idle_row
        {
            std::optional<double> longest;
            std::optional<double> spin;
            std::optional<double> cap;
            // the tuned schedulers': the starting scale of the rounds and
            // their tuner's wake cost
            std::optional<double> rounds_scale;
            std::optional<double> wake_cost;
        };

        // the rows of one scheduler and tuner: for pools of any size, and
        // per pool size
        struct idle_rows
        {
            std::optional<idle_row> any_size;
            std::map<std::size_t, idle_row> by_size;
        };

        std::optional<double> setting_value(
            hpx::util::section const& section, char const* key)
        {
            if (!section.has_entry(key))
                return std::nullopt;
            // as the runtime reads it (hpx::util::get_entry_as)
            double const value =
                hpx::util::from_string<double>(section.get_entry(key), -1.0);
            if (value < 0.0)
                return std::nullopt;
            return value;
        }

        idle_row read_row(hpx::util::section const& section)
        {
            return idle_row{setting_value(section, longest_key),
                setting_value(section, spin_key),
                setting_value(section, cap_key),
                setting_value(section, rounds_scale_key),
                setting_value(section, wake_cost_key)};
        }

        bool is_number(std::string const& text)
        {
            return !text.empty() &&
                std::all_of(text.begin(), text.end(),
                    [](char c) { return c >= '0' && c <= '9'; });
        }

        // the file's hpx.idle_tuning.<scheduler>.<tuner>[.<workers>], by
        // scheduler and tuner
        std::map<std::pair<std::string, std::string>, idle_rows> read_rows(
            hpx::util::section const& file)
        {
            std::map<std::pair<std::string, std::string>, idle_rows> rows;
            if (!file.has_section("hpx.idle_tuning"))
                return rows;
            hpx::util::section const* const table =
                file.get_section("hpx.idle_tuning");
            for (auto const& [scheduler, scheduler_section] :
                table->get_sections())
            {
                for (auto const& [tuner, tuner_section] :
                    scheduler_section.get_sections())
                {
                    idle_rows& r = rows[{scheduler, tuner}];
                    if (!tuner_section.get_entries().empty())
                        r.any_size = read_row(tuner_section);
                    for (auto const& [size, size_section] :
                        tuner_section.get_sections())
                    {
                        if (is_number(size))
                        {
                            r.by_size[std::stoul(size)] =
                                read_row(size_section);
                        }
                    }
                }
            }
            return rows;
        }

        // the value the lookup should give a pool of the given size: the
        // row of its size, else the row for any size, else the plain value
        std::pair<double, std::string> expected_value(idle_rows const& rows,
            std::size_t const workers,
            std::optional<double> idle_row::* const setting, double const plain)
        {
            if (auto const it = rows.by_size.find(workers);
                it != rows.by_size.end() && it->second.*setting)
            {
                return {*(it->second.*setting),
                    "the row of " + std::to_string(workers) + " workers"};
            }
            if (rows.any_size && (*rows.any_size).*setting)
                return {*((*rows.any_size).*setting), "the row for any size"};
            return {plain, "the plain setting"};
        }

        std::string value_text(double const value)
        {
            std::ostringstream os;
            os << value;
            return os.str();
        }

        // the two pool sizes of the child of one scheduler and tuner: the
        // first one with a row of its own if the file has one that fits
        // (smallest first), the second one without; 0 if there is no room
        // for a second pool
        std::pair<std::size_t, std::size_t> pool_sizes_for(
            idle_rows const& rows, std::size_t const cores)
        {
            std::size_t first = 0;
            for (auto const& [size, row] : rows.by_size)
            {
                if (size + 1 <= cores)
                {
                    first = size;
                    break;
                }
            }
            if (first == 0)
                first = cores >= 3 ? 2 : 1;
            std::size_t second = 0;
            for (std::size_t size = 1; first + size <= cores; ++size)
            {
                if (rows.by_size.count(size) == 0)
                {
                    second = size;
                    break;
                }
            }
            return {first, second};
        }

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        // The settings a scheduler was constructed with are protected
        // members of scheduler_base; a pointer to them is formed through a
        // derived class (never instantiated) and applied to a pool's
        // scheduler.
        struct idle_settings_of : hpx::threads::policies::scheduler_base
        {
            static double longest(
                hpx::threads::policies::scheduler_base const& s)
            {
                return s.*(&idle_settings_of::max_idle_backoff_time_);
            }
            static double spin(hpx::threads::policies::scheduler_base const& s)
            {
                return s.*(&idle_settings_of::min_idle_backoff_time_);
            }
        };

        // the child's lines: "pool <name> <workers> <longest> <spin> <cap>"
        // per pool, and for a tuned scheduler "tuned <name> <workers> <same>
        // <longest> <spin>", its tuning parameters of worker 0 and whether
        // every worker has the same ("tuned <name> <workers> none" if it has
        // no idle parameters)
        int write_idle_settings()
        {
            namespace policies = hpx::threads::policies;
            std::string const prefix = child_line_prefix("idle");
            // every digit of a setting, so that the parent compares values
            std::cout << std::setprecision(17);
            for (std::size_t i = 0; i != hpx::resource::get_num_thread_pools();
                ++i)
            {
                std::string const name = hpx::resource::get_pool_name(i);
                policies::scheduler_base const* const scheduler =
                    hpx::resource::get_thread_pool(name).get_scheduler();
                std::size_t const workers =
                    hpx::resource::get_num_threads(name);
                std::cout << prefix << "pool " << name << " " << workers << " "
                          << idle_settings_of::longest(*scheduler) << " "
                          << idle_settings_of::spin(*scheduler) << " "
                          << hpx::resource::get_thread_pool(name)
                                 .get_fast_idle_cap_time()
                          << "\n";

                auto const* const tuned = scheduler->find_tuning_parameters();
                if (tuned == nullptr)
                    continue;
                auto const& parameters = *tuned;
                std::size_t const longest_id =
                    parameters.find("hpx.max_idle_backoff_time");
                std::size_t const spin_id =
                    parameters.find("hpx.min_idle_backoff_time");
                if (longest_id == policies::scheduler_tuning_parameters::npos ||
                    spin_id == policies::scheduler_tuning_parameters::npos)
                {
                    std::cout << prefix << "tuned " << name << " " << workers
                              << " none\n";
                    continue;
                }
                float const longest = parameters.get<float>(0, longest_id);
                float const spin = parameters.get<float>(0, spin_id);
                bool same = true;
                for (std::size_t w = 1; w != workers; ++w)
                {
                    same = same &&
                        parameters.get<float>(w, longest_id) == longest &&
                        parameters.get<float>(w, spin_id) == spin;
                }
                std::cout << prefix << "tuned " << name << " " << workers << " "
                          << (same ? 1 : 0) << " " << longest << " " << spin
                          << "\n";

                // what the tuner started from: the scale of the rounds of
                // worker 0, and adaptive-spin's wake cost (-1 for another
                // tuner)
                std::size_t const scale_id =
                    parameters.find("hpx.idle_backoff_rounds_scale");
                double const scale =
                    scale_id == policies::scheduler_tuning_parameters::npos ?
                    -1.0 :
                    static_cast<double>(parameters.get<float>(0, scale_id));
                auto const* const adaptive =
                    dynamic_cast<policies::adaptive_spin_tuner const*>(
                        scheduler->find_tuner());
                double const wake = adaptive == nullptr ?
                    -1.0 :
                    static_cast<double>(adaptive->wake_cost(0));
                std::cout << prefix << "tuner " << name << " " << workers << " "
                          << scale << " " << wake << "\n";
            }
            std::cout << std::flush;
            return hpx::local::finalize();
        }
#endif

        // The workload of phase 3, as long as the given time: bursts of 16
        // tasks of 10 us each (task size medium), each after 20 ms of
        // silence, in which the idle workers run their fast idle rounds and
        // backoff steps. Of the burst workloads tried, this one made a process
        // fall into the slower state most often.
        void run_bursts(std::chrono::steady_clock::duration const length)
        {
            using clock = std::chrono::steady_clock;
            constexpr std::size_t tasks = 16;
            auto const end = clock::now() + length;
            while (clock::now() < end)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
                hpx::latch done(static_cast<std::ptrdiff_t>(tasks));
                for (std::size_t i = 0; i != tasks; ++i)
                {
                    hpx::post(hpx::threads::with_task_size<
                        hpx::threads::task_size::medium>([&done] {
                        auto const busy_until =
                            clock::now() + std::chrono::microseconds(10);
                        while (clock::now() < busy_until)
                        {
                        }
                        done.count_down(1);
                    }));
                }
                done.wait();
            }
        }

        // The child of phase 3 (--idle-measure): the default pool in fast
        // idle mode runs the workload for 0.2 s of warm-up and 1 s measured;
        // the lines "runs <worker> <count> <rounds> <time in ns>" give each
        // worker's runs of fast idle rounds measured in that second (the
        // pool's cap has to be set, see measuring_cap).
        int measure_fast_idle_runs()
        {
            namespace policies = hpx::threads::policies;
            hpx::threads::add_scheduler_mode(
                policies::scheduler_mode::fast_idle_mode);

            auto& pool = hpx::resource::get_thread_pool("default");
            std::size_t const workers =
                hpx::resource::get_num_threads("default");

            run_bursts(std::chrono::milliseconds(200));
            std::vector<hpx::threads::fast_idle_runs> before(workers);
            for (std::size_t w = 0; w != workers; ++w)
                before[w] = pool.get_fast_idle_runs(w);
            run_bursts(std::chrono::seconds(1));

            std::string const prefix = child_line_prefix("idle");
            for (std::size_t w = 0; w != workers; ++w)
            {
                hpx::threads::fast_idle_runs const after =
                    pool.get_fast_idle_runs(w);
                std::cout << prefix << "runs " << w << " "
                          << after.count - before[w].count << " "
                          << after.rounds - before[w].rounds << " "
                          << after.time_ns - before[w].time_ns << "\n";
            }
            std::cout << std::flush;

            hpx::threads::remove_scheduler_mode(
                policies::scheduler_mode::fast_idle_mode);
            return hpx::local::finalize();
        }
    }    // namespace

    int idle_child_main(int argc, char* argv[])
    {
        po::options_description desc("Options of a child of the idle area");
        // clang-format off
        desc.add_options()
            ("child", po::value<std::string>(),
                "run as a child of the given area")
            ("idle-first-pool", po::value<std::size_t>()->default_value(0),
                "the workers of the default pool; the others go to a pool "
                "'second' (0: one pool)")
            ("idle-measure",
                "measure the runs of fast idle rounds (phase 3) instead of "
                "writing the idle settings");
        // clang-format on

        std::size_t first = 0;
        bool measure = false;
        for (int i = 1; i < argc; ++i)
        {
            std::string const arg = argv[i];
            std::string const option = "--idle-first-pool=";
            if (arg.compare(0, option.size(), option) == 0)
                first = std::stoul(arg.substr(option.size()));
            else if (arg == "--idle-measure")
                measure = true;
        }

        hpx::local::init_params params;
        params.desc_cmdline = desc;
        if (measure)
        {
            return hpx::local::init(
                [](po::variables_map&) { return measure_fast_idle_runs(); },
                argc, argv, params);
        }
        if (first != 0)
        {
            // two pools of the scheduler of --hpx:queuing, one worker per
            // core, the first processing unit of each
            params.rp_callback = [first](hpx::resource::partitioner& rp,
                                     po::variables_map const&) {
                std::size_t const threads = rp.get_number_requested_threads();
                rp.create_thread_pool("default");
                if (threads > first)
                    rp.create_thread_pool("second");
                std::size_t added = 0;
                for (hpx::resource::numa_domain const& d : rp.numa_domains())
                {
                    for (hpx::resource::core const& c : d.cores())
                    {
                        if (added < threads && !c.pus().empty())
                        {
                            rp.add_resource(c.pus().front(),
                                added < first ? "default" : "second");
                        }
                        ++added;
                    }
                }
            };
        }

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        return hpx::local::init(
            [](po::variables_map&) { return write_idle_settings(); }, argc,
            argv, params);
#else
        return hpx::local::init(
            [](po::variables_map&) { return hpx::local::finalize(); }, argc,
            argv, params);
#endif
    }

    verify_result verify_idle(verify_context const& context)
    {
        verify_result result;

        // the timer resolution now, so that the driver reports it if it
        // differs from the one the file was measured under; it changes with
        // the other processes, so it is never a failure
        double const timer_resolution = tuning::timer_resolution_us();
        if (timer_resolution > 0.0)
        {
            context.context.fingerprint.add(
                timer_resolution_key, number(timer_resolution));
        }

#if !defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        result.lines.push_back(
            "this HPX has no idle backoff (HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF"
            "=OFF): nothing to check");
        return result;
#else
        hpx::util::section file;
        file.read(context.file);
        auto const all_rows = read_rows(file);
        if (all_rows.empty())
        {
            result.lines.push_back("no idle rows in the file");
            return result;
        }

        std::vector<std::string> extra;
        if (context.context.vm.count("check-ini"))
        {
            for (std::string const& s :
                context.context.vm["check-ini"].as<std::vector<std::string>>())
            {
                extra.push_back("--hpx:ini=" + s);
            }
        }

        std::size_t const cores =
            (std::max) (std::size_t(1), context.context.machine.cores);
        for (auto const& [key, rows] : all_rows)
        {
            auto const& [scheduler, tuner] = key;
            std::string const row_name = scheduler + "." + tuner;
            bool const tuned = is_tuned_scheduler(scheduler);
            if (!tuned && tuner != "none")
            {
                result.lines.push_back(row_name +
                    ": never taken (only the tuned schedulers have tuners), "
                    "not checked");
                continue;
            }

            auto const [first, second] = pool_sizes_for(rows, cores);
            std::vector<std::string> args = {
                "--hpx:threads=" + std::to_string(first + second),
                "--hpx:config=" + context.file, "--hpx:queuing=" + scheduler,
                "--hpx:ini=hpx.max_idle_backoff_time=" +
                    value_text(plain_longest),
                "--hpx:ini=hpx.min_idle_backoff_time=" + value_text(plain_spin),
                "--hpx:ini=hpx.fast_idle_cap_time=" + value_text(plain_cap),
                "--idle-first-pool=" + std::to_string(second == 0 ? 0 : first)};
            if (tuned)
            {
                // the tuner's plain settings, and a period so long that the
                // tuner changes nothing while the child reports
                args.push_back("--hpx:ini=hpx.scheduler_tuner=" + tuner);
                args.push_back("--hpx:ini=hpx.idle_backoff_rounds_scale=" +
                    value_text(plain_rounds_scale));
                args.push_back("--hpx:ini=hpx.scheduler_tuner.wake_cost=" +
                    value_text(plain_wake_cost));
                args.push_back("--hpx:ini=hpx.scheduler_tuner.period=3600000");
            }
            args.insert(args.end(), extra.begin(), extra.end());

            std::vector<std::string> lines;
            try
            {
                lines = run_child("idle", args);
            }
            catch (std::exception const& e)
            {
                result.failures.push_back(row_name + ": " + e.what());
                continue;
            }

            std::size_t pools = 0;
            for (std::string const& line : lines)
            {
                std::istringstream in(line);
                std::string tag, pool;
                in >> tag >> pool;
                double longest = 0.0, spin = 0.0, cap = 0.0;
                std::size_t workers = 0;
                int same = 1;
                if (tag == "pool")
                {
                    if (!(in >> workers >> longest >> spin >> cap))
                        continue;
                    ++pools;
                }
                else if (tag == "tuned")
                {
                    std::string word;
                    if (!(in >> workers >> word))
                        continue;
                    if (word == "none")
                    {
                        result.failures.push_back(row_name + ", pool " + pool +
                            ": the tuned scheduler has no idle tuning "
                            "parameters");
                        continue;
                    }
                    same = word == "1" ? 1 : 0;
                    if (!(in >> longest >> spin))
                        continue;
                }
                else if (tag == "tuner")
                {
                    // the tuner's starting point: compared with the rows
                    // to a thousandth (they aren't whole microseconds)
                    double scale = 0.0, wake = 0.0;
                    if (!(in >> workers >> scale >> wake))
                        continue;
                    std::string const where = row_name + ", pool " + pool +
                        " of " + std::to_string(workers) + " workers, tuner";
                    std::vector<std::tuple<char const*,
                        std::optional<double> idle_row::*, double, double>>
                        started;
                    if (scale >= 0.0)
                    {
                        started.emplace_back(rounds_scale_key,
                            &idle_row::rounds_scale, plain_rounds_scale, scale);
                    }
                    if (wake >= 0.0)
                    {
                        started.emplace_back(wake_cost_key,
                            &idle_row::wake_cost, plain_wake_cost, wake);
                    }
                    for (auto const& [setting, member, plain, value] : started)
                    {
                        auto [expected, from] =
                            expected_value(rows, workers, member, plain);
                        // a wake cost of 0 is the tuner's default: the
                        // worker's spin time, at least 1 us
                        if (member == &idle_row::wake_cost && expected <= 0.0)
                        {
                            auto const [row_spin, spin_from] = expected_value(
                                rows, workers, &idle_row::spin, plain_spin);
                            expected = (std::max) (row_spin, 1.0);
                            from += " (0: the spin, as " + spin_from + ")";
                        }
                        std::string const text = where + ": " + setting + " " +
                            value_text(value) + ", " + from + " says " +
                            value_text(expected);
                        if (std::abs(value - expected) <=
                            1e-3 * (std::max) (1.0, std::abs(expected)))
                            result.lines.push_back(text);
                        else
                            result.failures.push_back(text);
                    }
                    continue;
                }
                else
                {
                    continue;
                }

                std::string const where = row_name + ", pool " + pool + " of " +
                    std::to_string(workers) + " workers" +
                    (tag == "tuned" ? ", tuning parameters" : "");
                // the cap is a setting of the pool, not a tuning parameter
                std::vector<std::tuple<char const*,
                    std::optional<double> idle_row::*, double, double>>
                    checked = {{longest_key, &idle_row::longest, plain_longest,
                                   longest},
                        {spin_key, &idle_row::spin, plain_spin, spin}};
                if (tag == "pool")
                    checked.emplace_back(
                        cap_key, &idle_row::cap, plain_cap, cap);
                for (auto const& [setting, member, plain, value] : checked)
                {
                    auto const [expected, from] =
                        expected_value(rows, workers, member, plain);
                    std::string const text = where + ": " + setting + " " +
                        value_text(value) + ", " + from + " says " +
                        value_text(expected);
                    if (std::abs(value - expected) < 0.5)
                        result.lines.push_back(text);
                    else
                        result.failures.push_back(text);
                }
                if (same == 0)
                {
                    result.failures.push_back(
                        where + ": the workers' parameters differ");
                }
            }
            std::size_t const expected_pools = second == 0 ? 1 : 2;
            if (pools != expected_pools)
            {
                result.failures.push_back(row_name + ": " +
                    std::to_string(pools) + " pools read back, expected " +
                    std::to_string(expected_pools));
            }
        }
        return result;
#endif
    }
}    // namespace hpx_tune

// the first area: it measures in this process, on which nothing of HPX runs;
// its check runs children with the runtime
HPX_TUNE_REGISTER_AREA(idle,
    hpx_tune::area{"idle", "tune the scheduler's idle settings", 0,
        &hpx_tune::idle_options, &hpx_tune::tune_idle,
        &hpx_tune::idle_child_main, &hpx_tune::verify_idle})
