//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/init_runtime_local.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/tuning.hpp>

#include "area.hpp"
#include "child.hpp"
#include "chunk_area.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace po = hpx::program_options;
namespace tuning = hpx::tuning;

namespace hpx_tune {

    namespace {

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

        // the options a child of the chunk area understands besides HPX's
        po::options_description child_options()
        {
            po::options_description desc(
                "Options of a child of the chunk area");
            // clang-format off
            desc.add_options()
                ("child", po::value<std::string>(),
                    "run as a child of the given area")
                ("chunk-regions", po::value<std::size_t>()->default_value(2000),
                    "the regions timed together for one sample")
                ("chunk-chains", po::value<std::size_t>()->default_value(50),
                    "the chains of continuations timed together for one "
                    "sample")
                ("repeats", po::value<std::size_t>()->default_value(21),
                    "the samples of each executor and number of indices")
                ("chunk-verify",
                    "read back each executor's minimal chunk time instead of "
                    "timing regions (hpx_tune --check)")
                ("chunk-table",
                    "time fixed shapes of loops for the table of the cores "
                    "by work instead of timing regions");
            // clang-format on
            return desc;
        }

        // The loops whose cores every rule of task_size_chunk_size agrees
        // on, in nanoseconds of work on one core: one core for a loop that
        // takes no longer than an iteration, or than half of starting the
        // cores; every available core for a loop that takes four times as
        // long as all of them would need, by any of the costs, to break even
        // (the cost of a core over the square of the cores, the start, and
        // chunks_per_core chunks of the minimal chunk time on each core).
        // The check then holds for whichever rule the runtime has, and
        // doesn't copy one. A probe is a loop of count iterations of the
        // given time each: 1 ns, unless the count of a loop that long
        // wouldn't fit a std::size_t (32-bit builds).
        struct core_probe
        {
            std::size_t work = 0;
            std::size_t cores = 0;
            std::chrono::nanoseconds iteration{1};
        };

        // With a table of the cores by work, the loops at each of its
        // breakpoints and a nanosecond below, in whole nanoseconds as the
        // runtime takes them: the cores the table gives for that work (those
        // of the last breakpoint it reaches, one below the first), at most
        // the available ones.
        std::vector<core_probe> table_probes(
            std::vector<hpx::execution::experimental::detail::
                    cores_by_work_entry> const& table,
            std::size_t const available)
        {
            std::size_t const max_cores =
                (std::max) (available, std::size_t(1));
            auto const cores_at = [&](std::size_t const work_ns) {
                double const work_ps = static_cast<double>(work_ns) * 1000.0;
                std::size_t cores = 1;
                for (auto const& entry : table)
                {
                    if (work_ps < entry.work_ps)
                        break;
                    cores = entry.cores;
                }
                return (std::min) (cores, max_cores);
            };

            std::set<std::size_t> works;
            for (auto const& entry : table)
            {
                auto const work =
                    (std::max) (static_cast<std::size_t>(
                                    std::ceil(entry.work_ps / 1000.0)),
                        std::size_t(1));
                works.insert(work);
                if (work >= 2)
                    works.insert(work - 1);
            }
            std::vector<core_probe> probes;
            for (std::size_t const work : works)
                probes.push_back({work, cores_at(work)});
            return probes;
        }

        std::vector<core_probe> core_probes(
            hpx::execution::experimental::chunking_costs const& costs,
            std::size_t const per_core, std::size_t const available)
        {
            if (costs.cores_by_work != nullptr && !costs.cores_by_work->empty())
                return table_probes(*costs.cores_by_work, available);

            std::size_t const max_cores =
                (std::max) (available, std::size_t(1));
            // the costs are at most a second (the runtime refuses more), so
            // the work fits 64 bits for any count of cores HPX runs
            auto const ns = [](auto const d) {
                return static_cast<std::uint64_t>(
                    (std::max) (d.count(), decltype(d.count())(0)));
            };
            std::uint64_t const core = ns(costs.core_cost);
            std::uint64_t const start = ns(costs.start_cost);
            std::uint64_t const n = max_cores;

            std::vector<core_probe> probes{{1, 1}};
            if (start >= 4 &&
                start / 2 <= (std::numeric_limits<std::size_t>::max)())
                probes.push_back({static_cast<std::size_t>(start / 2), 1});
            std::uint64_t const huge = 4 *
                (std::max) ({n * n * core, n * start,
                    n * static_cast<std::uint64_t>(per_core),
                    std::uint64_t(1000000)});
            // longer iterations if the count doesn't fit: a loop at least as
            // long has the same cores
            std::uint64_t const max_count =
                (std::numeric_limits<std::size_t>::max)();
            // both rounded up (huge is at least 1), without overflowing
            std::uint64_t const iteration_ns = (huge - 1) / max_count + 1;
            probes.push_back({static_cast<std::size_t>(
                                  (huge - 1) / iteration_ns + 1),
                max_cores,
                std::chrono::nanoseconds(
                    static_cast<std::chrono::nanoseconds::rep>(iteration_ns))});
            return probes;
        }

        // A table of the cores by work as "<work ps>:<cores>,...", "-" if
        // there is none, to compare the runtime's with the file's.
        std::string table_text(std::vector<hpx::execution::experimental::
                detail::cores_by_work_entry> const* const table)
        {
            if (table == nullptr || table->empty())
                return "-";
            std::string text;
            for (auto const& entry : *table)
            {
                if (!text.empty())
                    text += ',';
                text += hpx::util::format("{}:{}",
                    static_cast<std::int64_t>(std::llround(entry.work_ps)),
                    entry.cores);
            }
            return text;
        }

        // A child's line for hpx_tune --check: an executor's minimal chunk
        // time in nanoseconds, whether task_size_chunk_size chunks a loop by
        // it and by its costs or table (1) or not (0), its cost of a core, of
        // starting the cores and of a continuation in nanoseconds, and its
        // table of the cores by work (see table_text), and the composition
        // of its pool if the runtime reads values for compositions ("-" if
        // not).
        template <typename Executor>
        void verify_executor(Executor const& exec, std::string const& name,
            std::string const& prefix, std::string const& composition)
        {
            namespace ex = hpx::execution::experimental;
            auto const costs = ex::get_chunking_costs(exec);
            auto const value = costs.min_chunk_time;

            // a nano body (1 ns per iteration): the loops every rule agrees
            // on take the cores it agrees on, a core's work has chunks of the
            // value on two cores
            ex::task_size_chunk_size const tscs;
            auto const iteration = std::chrono::nanoseconds(1);
            std::size_t const per_core =
                static_cast<std::size_t>(value.count()) *
                ex::detail::get_task_size_chunk_size_defaults().chunks_per_core;
            bool cores_follow = true;
            // the child runs one pool, of every worker: every executor has
            // them all (the count of the executor itself can come from its
            // default parameters, which apply the rule)
            for (core_probe const& p :
                core_probes(costs, per_core, hpx::get_num_worker_threads()))
            {
                cores_follow = cores_follow &&
                    tscs.processing_units_count(exec, p.iteration, p.work) ==
                        p.cores;
            }
            bool const chunks_follow =
                tscs.get_chunk_size(exec, iteration, 2, per_core) ==
                static_cast<std::size_t>(value.count());

            hpx::util::format_to(std::cout,
                "{}verify {} {} {} {} {} {} {} {}\n", prefix, name,
                value.count(), cores_follow && chunks_follow ? 1 : 0,
                costs.core_cost.count(), costs.start_cost.count(),
                costs.continuation_cost.count(),
                table_text(costs.cores_by_work), composition);
        }

        // A value the file gives an executor for a pool, in nanoseconds as
        // the runtime reads it: that of the first of the pool's sections
        // that has it (its pool size), else the executor's, else for the
        // costs the global one; nothing if none has it. key is
        // min_chunk_time_us (in microseconds), core_cost_ns, start_cost_ns or
        // continuation_cost_ns (in nanoseconds). A global 0 and a
        // continuation_cost_ns of 0 stand for the default, as unset.
        std::optional<std::int64_t> file_value(hpx::util::section const& file,
            std::string const& executor,
            std::vector<std::string> const& sections, std::string const& key)
        {
            bool const micro = key == "min_chunk_time_us";
            std::vector<std::string> entries;
            for (std::string const& section : sections)
            {
                entries.push_back(
                    hpx::util::format("hpx.task_size_chunk_size.{}.{}.{}",
                        executor, section, key));
            }
            entries.push_back(hpx::util::format(
                "hpx.task_size_chunk_size.{}.{}", executor, key));
            std::string const global = "hpx.task_size_chunk_size." + key;
            if (!micro)
            {
                entries.push_back(global);
            }
            for (std::string const& entry : entries)
            {
                if (file.has_entry(entry))
                {
                    double const v = std::stod(file.get_entry(entry));
                    std::int64_t const ns = micro ?
                        std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::duration<double, std::micro>(v))
                            .count() :
                        std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::duration<double, std::nano>(v))
                            .count();
                    // compared as the runtime converts it: below a
                    // nanosecond is 0
                    if (ns == 0 &&
                        (entry == global || key == "continuation_cost_ns"))
                    {
                        continue;
                    }
                    return ns;
                }
            }
            return std::nullopt;
        }

        // The table of the cores by work the file gives an executor for a
        // pool, as the runtime reads it (see table_text): that of the first
        // of the pool's sections that has one, else the executor's; "-" if
        // none has one. An entry that is empty or isn't a table is passed
        // over, as the runtime does; every one of them that isn't a table
        // is added to invalid, also behind a table that applies here, as the
        // runtime ignores it for other pools too.
        std::string table_text_of_file(hpx::util::section const& file,
            std::string const& executor,
            std::vector<std::string> const& sections,
            std::vector<std::string>& invalid)
        {
            std::vector<std::string> entries;
            for (std::string const& section : sections)
            {
                entries.push_back(hpx::util::format(
                    "hpx.task_size_chunk_size.{}.{}.cores_by_work_us", executor,
                    section));
            }
            entries.push_back(hpx::util::format(
                "hpx.task_size_chunk_size.{}.cores_by_work_us", executor));
            std::string text = "-";
            for (std::string const& entry : entries)
            {
                if (!file.has_entry(entry))
                    continue;
                std::string const value = file.get_entry(entry);
                auto const table =
                    hpx::execution::experimental::detail::parse_cores_by_work(
                        value);
                if (!table.empty())
                {
                    if (text == "-")
                        text = table_text(&table);
                }
                else if (value.find_first_not_of(" \t") != std::string::npos)
                {
                    invalid.push_back(
                        hpx::util::format("{} = {}", entry, value));
                }
            }
            return text;
        }

        // A pool size the file has values for.
        struct file_pool
        {
            std::string section;
            std::size_t size = 0;
        };

        // the pool sizes the file has sections for (hpx.task_size_chunk_size.
        // <executor>.<pool size>, at most the machine's cores)
        std::vector<file_pool> file_pools(
            hpx::util::section const& file, std::size_t const cores)
        {
            std::map<std::string, file_pool> pools;
            for (std::string const& executor : tuning::chunk_executors())
            {
                // an executor without values of its own has no section
                std::string const executor_section =
                    "hpx.task_size_chunk_size." + executor;
                if (!file.has_section(executor_section))
                    continue;
                hpx::util::section const* const sec =
                    file.get_section(executor_section);
                for (auto const& [name, sub] : sec->get_sections())
                {
                    if (!name.empty() &&
                        name.find_first_not_of("0123456789") ==
                            std::string::npos)
                    {
                        std::size_t const size = std::stoul(name);
                        if (size != 0 && (cores == 0 || size <= cores) &&
                            pools.find(name) == pools.end())
                        {
                            pools[name] = file_pool{name, size};
                        }
                    }
                }
            }
            std::vector<file_pool> result;
            for (auto const& [name, pool] : pools)
                result.push_back(pool);
            return result;
        }

        // A more specific section holds only what differs from the one
        // HPX falls back to, key by key: a pool size
        // (hpx.task_size_chunk_size.<executor>.<pool size>) falls back to
        // the executor, the executor to HPX's default. A setting equal to
        // what HPX falls back to is dropped, so that it follows a change of
        // the more general one; a section left empty is dropped too.
        void drop_repeated_settings(std::vector<tuning::ini_section>& sections)
        {
            std::string const prefix = "hpx.task_size_chunk_size.";
            std::map<std::string, std::string> values;
            for (tuning::ini_section const& s : sections)
                for (tuning::tuned_setting const& setting : s.settings)
                    values[setting.key] = setting.value;

            for (tuning::ini_section& s : sections)
            {
                if (s.name.compare(0, prefix.size(), prefix) != 0)
                    continue;
                // <executor> or <executor>.<pool>
                std::string const rest = s.name.substr(prefix.size());
                std::size_t const dot = rest.find('.');
                std::string const executor = rest.substr(0, dot);
                std::string const pool = dot == std::string::npos ?
                    std::string() :
                    rest.substr(dot + 1);

                std::vector<tuning::tuned_setting> settings;
                for (tuning::tuned_setting& setting : s.settings)
                {
                    // what HPX takes where this setting isn't: the
                    // executor's value for a pool size, else the default
                    bool repeated = setting.is_default;
                    if (!pool.empty())
                    {
                        std::string const leaf =
                            setting.key.substr(setting.key.rfind('.') + 1);
                        if (auto const it =
                                values.find(prefix + executor + "." + leaf);
                            it != values.end())
                        {
                            repeated = it->second == setting.value;
                        }
                    }
                    if (!repeated)
                        settings.push_back(HPX_MOVE(setting));
                }
                s.settings = HPX_MOVE(settings);
            }
            sections.erase(std::remove_if(sections.begin(), sections.end(),
                               [](tuning::ini_section const& s) {
                                   return s.settings.empty();
                               }),
                sections.end());
        }

        // the chunk area's part of the report: what it measured for, every
        // region time, the fitted costs and the settings with their reasons
        std::string report(std::vector<std::size_t> const& pool_sizes,
            std::size_t const regions, std::size_t const runs,
            tuning::chunk_rule const rule, double const default_us,
            std::size_t const chunks_per_core,
            std::vector<tuning::region_time> const& measured,
            std::vector<std::size_t> const& run_of,
            std::vector<tuning::region_time> const& times,
            std::vector<tuning::chunk_cost> const& costs,
            std::vector<tuning::continuation_time> const& measured_chains,
            std::vector<std::size_t> const& chain_run_of,
            std::vector<tuning::continuation_time> const& chain_times,
            std::vector<tuning::continuation_cost> const& continuation_costs,
            std::vector<tuning::table_shape_time> const& table_times,
            std::vector<std::string> const& without_work,
            std::vector<tuning::ini_section> const& sections)
        {
            std::vector<std::string> sizes;
            for (std::size_t const size : pool_sizes)
                sizes.push_back(std::to_string(size));

            auto const region_time = [](tuning::region_time const& t,
                                         std::string const* run) {
                std::vector<std::pair<std::string, std::string>> members;
                if (run != nullptr)
                    members.emplace_back("run", *run);
                members.emplace_back(
                    "executor", tuning::json_string(t.executor));
                members.emplace_back("pool_size", std::to_string(t.pool_size));
                members.emplace_back("cores", std::to_string(t.cores));
                members.emplace_back("indices", std::to_string(t.indices));
                members.emplace_back("time_us", tuning::to_json(t.time_us));
                return tuning::json_object(members);
            };

            std::vector<std::string> measured_times;
            for (std::size_t i = 0; i != measured.size(); ++i)
            {
                std::string const run = std::to_string(run_of[i]);
                measured_times.push_back(region_time(measured[i], &run));
            }
            std::vector<std::string> region_times;
            for (tuning::region_time const& t : times)
                region_times.push_back(region_time(t, nullptr));

            std::vector<std::string> fitted;
            for (tuning::chunk_cost const& c : costs)
            {
                fitted.push_back(tuning::json_object({
                    {"executor", tuning::json_string(c.executor)},
                    {"pool_size", std::to_string(c.pool_size)},
                    {"cores", std::to_string(c.cores)},
                    {"region_us", tuning::json_number(c.region_us)},
                    {"chunk_us", tuning::json_number(c.chunk_us)},
                    {"residual_us", tuning::json_number(c.residual_us)},
                    {"time_at_pool_size_us",
                        tuning::json_number(c.time_at_pool_size_us)},
                    {"spread", tuning::json_number(c.spread)},
                }));
            }

            auto const chain_time = [](tuning::continuation_time const& t,
                                        std::string const* run) {
                std::vector<std::pair<std::string, std::string>> members;
                if (run != nullptr)
                    members.emplace_back("run", *run);
                members.emplace_back(
                    "executor", tuning::json_string(t.executor));
                members.emplace_back("pool_size", std::to_string(t.pool_size));
                members.emplace_back("length", std::to_string(t.length));
                members.emplace_back("time_us", tuning::to_json(t.time_us));
                return tuning::json_object(members);
            };
            std::vector<std::string> measured_chain_times;
            for (std::size_t i = 0; i != measured_chains.size(); ++i)
            {
                std::string const run = std::to_string(chain_run_of[i]);
                measured_chain_times.push_back(
                    chain_time(measured_chains[i], &run));
            }
            std::vector<std::string> combined_chain_times;
            for (tuning::continuation_time const& t : chain_times)
                combined_chain_times.push_back(chain_time(t, nullptr));
            std::vector<std::string> fitted_continuations;
            for (tuning::continuation_cost const& c : continuation_costs)
            {
                fitted_continuations.push_back(tuning::json_object({
                    {"executor", tuning::json_string(c.executor)},
                    {"pool_size", std::to_string(c.pool_size)},
                    {"chain_us", tuning::json_number(c.chain_us)},
                    {"continuation_us", tuning::json_number(c.continuation_us)},
                    {"residual_us", tuning::json_number(c.residual_us)},
                    {"spread", tuning::json_number(c.spread)},
                }));
            }

            std::vector<std::string> shapes;
            for (tuning::table_shape_time const& t : table_times)
            {
                shapes.push_back(tuning::json_object({
                    {"executor", tuning::json_string(t.executor)},
                    {"pool_size", std::to_string(t.pool_size)},
                    {"loop", tuning::json_string(t.loop)},
                    {"elements", std::to_string(t.elements)},
                    {"placement", tuning::json_string(t.placement)},
                    {"work_us", tuning::json_number(t.work_us)},
                    {"cores", std::to_string(t.cores)},
                    {"median_us", tuning::json_number(t.median_us)},
                }));
            }

            std::vector<std::string> loop_names;
            for (std::string const& loop : without_work)
                loop_names.push_back(tuning::json_string(loop));

            std::vector<std::string> chosen;
            for (tuning::ini_section const& s : sections)
            {
                for (tuning::tuned_setting const& setting : s.settings)
                    chosen.push_back(tuning::to_json(setting));
            }

            return tuning::json_object({
                {"pool_sizes", tuning::json_array(sizes)},
                {"regions", std::to_string(regions)},
                {"runs", std::to_string(runs)},
                {"rule", tuning::json_string(tuning::to_string(rule))},
                {"default_min_chunk_time_us", tuning::json_number(default_us)},
                {"chunks_per_core", std::to_string(chunks_per_core)},
                {"measured_region_times", tuning::json_array(measured_times)},
                {"region_times", tuning::json_array(region_times)},
                {"costs", tuning::json_array(fitted)},
                {"measured_chain_times",
                    tuning::json_array(measured_chain_times)},
                {"chain_times", tuning::json_array(combined_chain_times)},
                {"continuation_costs",
                    tuning::json_array(fitted_continuations)},
                {"table_shape_times", tuning::json_array(shapes)},
                {"loops_without_work", tuning::json_array(loop_names)},
                {"settings", tuning::json_array(chosen)},
            });
        }

        // The pool sizes timed without --chunk-pool-size: the machine's
        // whole domains (machine_description) and half a NUMA domain, as
        // pools smaller than a domain have regions of their own costs. The
        // smallest whole domain is a NUMA domain (or the machine, if it has
        // only one).
        std::vector<std::size_t> default_pool_sizes(
            tuning::machine_description const& machine)
        {
            std::vector<std::size_t> sizes = machine.pool_sizes;
            if (!sizes.empty() && sizes.front() / 2 != 0)
                sizes.insert(sizes.begin(), sizes.front() / 2);
            return sizes;
        }
    }    // namespace

    namespace {

        // When the written values take effect: task_size_chunk_size reads
        // them, which the parallel algorithms use by default only if HPX was
        // built with HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS=ON, and it times a
        // loop only if the loop body has a task size.
        std::string applies_note()
        {
#if defined(HPX_HAVE_TASK_SIZE_DEFAULT_PARAMETERS)
            return "the values take effect for loops chunked by "
                   "task_size_chunk_size, the default of this HPX "
                   "(HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS=ON), whose body "
                   "has a task size";
#else
            return "the values take effect only for loops with "
                   "task_size_chunk_size attached to their policy, whose "
                   "body has a task size: this HPX was built with "
                   "HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS=OFF";
#endif
        }

        std::string workers(
            std::size_t const cores, std::size_t const pool_size)
        {
            if (cores == pool_size)
                return hpx::util::format("{} workers", pool_size);
            return hpx::util::format("{} of {} workers", cores, pool_size);
        }
    }    // namespace

    po::options_description chunk_options()
    {
        po::options_description desc("Options of the chunk area (--chunk)");
        // clang-format off
        desc.add_options()
            ("chunk-pool-size", po::value<std::vector<std::size_t>>(),
                "a pool size in workers (one per core) to time the regions "
                "for; may be given more than once (default: half a NUMA "
                "domain, the whole NUMA domains, sockets and the machine)")
            ("chunk-rule", po::value<std::string>()->default_value("fitted"),
                "how the minimal run time of a chunk follows from the region "
                "times: 'fitted' (from the fitted region and chunk costs) or "
                "'ratio' (from the region times for as many indices as "
                "workers)")
            ("chunk-regions", po::value<std::size_t>()->default_value(2000),
                "the regions timed together for one sample")
            ("chunk-chains", po::value<std::size_t>()->default_value(50),
                "the chains of continuations timed together for one sample")
            ("chunk-runs", po::value<std::size_t>()->default_value(3),
                "how many children time the regions of each pool size, one "
                "after the other; the median of their times is used");
        // clang-format on
        return desc;
    }

    area_result tune_chunk(area_context const& context)
    {
        po::variables_map const& vm = context.vm;
        tuning::machine_description const& machine = context.machine;
        std::size_t const repeats = context.options.repeats;
        bool const verbose = context.verbose;

        std::vector<std::size_t> pool_sizes;
        if (vm.count("chunk-pool-size"))
        {
            pool_sizes = vm["chunk-pool-size"].as<std::vector<std::size_t>>();
        }
        else
        {
            pool_sizes = default_pool_sizes(machine);
        }

        std::string const rule_name = vm["chunk-rule"].as<std::string>();
        std::optional<tuning::chunk_rule> const rule =
            tuning::chunk_rule_from_string(rule_name);
        if (!rule)
        {
            throw std::invalid_argument(hpx::util::format(
                "--chunk-rule: unknown rule '{}'", rule_name));
        }

        // one worker per core: every pus / cores-th PU
        std::size_t const pu_step = machine.cores == 0 ?
            1 :
            (std::max) (std::size_t(1), machine.pus / machine.cores);
        std::size_t const regions = vm["chunk-regions"].as<std::size_t>();
        std::size_t const chains = vm["chunk-chains"].as<std::size_t>();
        std::size_t const runs = vm["chunk-runs"].as<std::size_t>();
        if (runs == 0)
            throw std::invalid_argument("--chunk-runs: must be at least 1");

        // The children measure with the values of the areas that feed the
        // time of a loop, if they ran before this one (area::order), as an
        // application started with the file would run; the costs are times
        // of regions, but the table of cores by work and the check of the
        // cores of loops depend on that time.
        std::vector<std::string> const earlier =
            earlier_settings(context, {"memory", "algorithms"});

        // The runs differ more than the samples of one run do (a child's
        // workers, the other processes on the machine), so each pool size
        // is timed by several children, one after the other, and the
        // median of their times is used.
        // a child's lines, after checking that it runs with the given
        // settings (the earlier areas' values, and for the table this area's
        // costs)
        auto const child_lines = [&](std::vector<std::string> const& args,
                                     std::vector<std::string> const& settings) {
            std::vector<std::string> lines = run_child("chunk", args);
            if (std::vector<std::string> const missing =
                    missing_earlier_settings(settings, lines);
                !missing.empty())
            {
                throw std::runtime_error(
                    "a child of the chunk area doesn't run with the value of " +
                    missing.front());
            }
            return lines;
        };

        std::vector<tuning::region_time> measured;
        std::vector<std::size_t> run_of;
        std::vector<tuning::continuation_time> measured_chains;
        std::vector<std::size_t> chain_run_of;
        auto const time_pool =
            [&](std::vector<std::string> args,
                std::vector<tuning::region_time>& into,
                std::vector<tuning::continuation_time>& chains_into) {
                args.push_back(
                    hpx::util::format("--chunk-regions={}", regions));
                args.push_back(hpx::util::format("--chunk-chains={}", chains));
                args.push_back(hpx::util::format("--repeats={}", repeats));
                args.insert(args.end(), earlier.begin(), earlier.end());
                for (std::size_t run = 0; run != runs; ++run)
                {
                    for (std::string const& line : child_lines(args, earlier))
                    {
                        if (auto const time = tuning::from_line(line))
                        {
                            into.push_back(*time);
                            measured.push_back(*time);
                            run_of.push_back(run);
                        }
                        else if (auto const chain =
                                     tuning::continuation_from_line(line))
                        {
                            chains_into.push_back(*chain);
                            measured_chains.push_back(*chain);
                            chain_run_of.push_back(run);
                        }
                    }
                }
            };

        std::vector<tuning::region_time> sized;
        std::vector<tuning::continuation_time> sized_chains;
        for (std::size_t const size : pool_sizes)
        {
            time_pool({hpx::util::format("--hpx:threads={}", size),
                          hpx::util::format("--hpx:pu-step={}", pu_step)},
                sized, sized_chains);
        }

        std::vector<tuning::region_time> const times =
            tuning::median_of_runs(sized);
        std::vector<tuning::continuation_time> const chain_times =
            tuning::median_of_continuation_runs(sized_chains);
        std::vector<tuning::continuation_cost> const continuation_costs =
            tuning::fit_continuation_costs(chain_times);

        std::vector<tuning::chunk_cost> const costs =
            tuning::fit_chunk_costs(times);
        // the minimal run time and the chunks per core of task_size_chunk_size
        // as HPX ships them (this process doesn't start the runtime, so no
        // configuration changes them); the values are relative to these
        auto const defaults = hpx::execution::experimental::detail::
            get_task_size_chunk_size_defaults();
        std::size_t const chunks_per_core = defaults.chunks_per_core;
        double const default_us =
            std::chrono::duration<double, std::micro>(defaults.min_chunk_time)
                .count();
        std::vector<tuning::ini_section> sections =
            tuning::chunk_sections(costs, default_us, *rule, chunks_per_core);
        tuning::add_chunking_cost_settings(sections, costs, chunks_per_core);
        tuning::add_continuation_cost_settings(sections, continuation_costs);

        // the costs as settings for the table's children: task_size_chunk_size
        // makes a loop's chunks from them, as in an application started with
        // the file, so the table learns its cores for those chunks
        std::vector<std::string> const cost_settings =
            settings_options(sections);
        std::vector<std::string> table_settings = earlier;
        table_settings.insert(
            table_settings.end(), cost_settings.begin(), cost_settings.end());

        // The table of the cores a loop gets by its work, from shapes of a
        // few loops on each pool size (tuning::measure_table_times): each
        // number of cores in the chunks task_size_chunk_size makes for it, by
        // as many children as the regions; with a third of the regions'
        // repetitions (at least 3), as each shape's time is a whole loop.
        // The children run with the earlier areas' values (the work a loop
        // is estimated at, which the table maps to cores, depends on them)
        // and with this area's costs (the chunks depend on them).
        std::size_t const table_repeats =
            (std::max) (repeats / 3, std::size_t(3));
        std::vector<tuning::table_shape_time> table_measured;
        for (std::size_t const size : pool_sizes)
        {
            std::vector<std::string> args{
                hpx::util::format("--hpx:threads={}", size),
                hpx::util::format("--hpx:pu-step={}", pu_step), "--chunk-table",
                hpx::util::format("--repeats={}", table_repeats)};
            args.insert(
                args.end(), table_settings.begin(), table_settings.end());
            for (std::size_t run = 0; run != runs; ++run)
            {
                for (std::string const& line :
                    child_lines(args, table_settings))
                {
                    if (auto const shape = tuning::table_time_from_line(line))
                        table_measured.push_back(*shape);
                }
            }
        }
        std::vector<tuning::table_shape_time> const table_times =
            tuning::median_of_table_runs(table_measured);

        // a loop whose algorithm gives its iterations no run time has no
        // work, and the tables are learned without it: said in the file and
        // the output, an error if no loop is left
        std::vector<std::string> const without_work =
            tuning::loops_without_work(table_times);
        std::string without_work_note;
        if (!without_work.empty())
        {
            std::set<std::string> loops;
            for (tuning::table_shape_time const& t : table_times)
                loops.insert(t.loop);
            std::string names;
            for (std::string const& loop : without_work)
                names += (names.empty() ? "" : ", ") + loop;
            if (without_work.size() == loops.size())
            {
                throw std::runtime_error(hpx::util::format(
                    "chunk: no loop of the tables has a work estimate ({}): "
                    "HPX gives their iterations no run time, so there is "
                    "nothing to learn the tables from",
                    names));
            }
            without_work_note = hpx::util::format(
                "no work estimate for {} (HPX gives their iterations no run "
                "time), the tables are learned from the other loops",
                names);
            hpx::util::format_to(std::cout, "chunk: {}\n", without_work_note);
        }

        tuning::add_cores_by_work_settings(sections, table_times);

        std::vector<std::string> comments;
        comments.push_back("chunk: " + applies_note());
        if (!without_work_note.empty())
            comments.push_back("chunk: " + without_work_note);
        if (!earlier.empty())
        {
            comments.push_back(hpx::util::format(
                "chunk: measured with the {} values of the memory and "
                "algorithms areas above",
                earlier.size()));
        }
        for (tuning::chunk_cost const& c : costs)
        {
            comments.push_back(hpx::util::format(
                "chunk: {} on {}: region {} us, chunk {} us (residual {} us)",
                c.executor, workers(c.cores, c.pool_size), number(c.region_us),
                number(c.chunk_us), number(c.residual_us)));
        }
        for (tuning::continuation_cost const& c : continuation_costs)
        {
            comments.push_back(hpx::util::format(
                "chunk: {} on {}: continuation {} us, chain {} us (residual "
                "{} us)",
                c.executor, workers(c.pool_size, c.pool_size),
                number(c.continuation_us), number(c.chain_us),
                number(c.residual_us)));
        }

        for (tuning::ini_section const& s : sections)
        {
            for (tuning::tuned_setting const& setting : s.settings)
            {
                std::string const suffix = ".cores_by_work_us";
                if (setting.key.size() > suffix.size() &&
                    setting.key.compare(setting.key.size() - suffix.size(),
                        suffix.size(), suffix) == 0)
                {
                    comments.push_back(hpx::util::format(
                        "chunk: {}: cores by work {}", s.name, setting.value));
                }
            }
        }

        drop_repeated_settings(sections);

        if (verbose)
        {
            for (std::size_t i = 0; i != measured.size(); ++i)
            {
                tuning::region_time const& t = measured[i];
                hpx::util::format_to(std::cout,
                    "chunk: run {}, {}, {}, {} indices: {} us\n", run_of[i],
                    t.executor, workers(t.cores, t.pool_size), t.indices,
                    number(t.time_us.median));
            }
            for (tuning::region_time const& t : times)
            {
                hpx::util::format_to(std::cout,
                    "chunk: {}, {}, {} indices: {} us (quartiles {} to {})\n",
                    t.executor, workers(t.cores, t.pool_size), t.indices,
                    number(t.time_us.median), number(t.time_us.q1),
                    number(t.time_us.q3));
            }
            for (tuning::continuation_time const& t : chain_times)
            {
                hpx::util::format_to(std::cout,
                    "chunk: {}, {}, chain of {}: {} us (quartiles {} to {})\n",
                    t.executor, workers(t.pool_size, t.pool_size), t.length,
                    number(t.time_us.median), number(t.time_us.q1),
                    number(t.time_us.q3));
            }
        }

        if (verbose)
        {
            for (tuning::table_shape_time const& t : table_times)
            {
                hpx::util::format_to(std::cout,
                    "chunk: table, {}, {}, {} of {}, {} (work {} us) on {} "
                    "cores: {} us\n",
                    t.executor, workers(t.pool_size, t.pool_size), t.loop,
                    t.elements, t.placement, number(t.work_us), t.cores,
                    number(t.median_us));
            }
        }

        hpx::util::format_to(std::cout,
            "chunk: {} sections ({} pool sizes, {} runs each, rule {}, {} "
            "shapes of loops for the tables)\n",
            sections.size(), pool_sizes.size(), runs, tuning::to_string(*rule),
            table_times.size());
        for (tuning::ini_section const& s : sections)
        {
            for (tuning::tuned_setting const& setting : s.settings)
            {
                hpx::util::format_to(std::cout, "  {} = {} ({}{})\n",
                    setting.key, setting.value, setting.reason,
                    setting.is_default ? ", HPX's default" : "");
            }
        }
        hpx::util::format_to(std::cout, "chunk: {}\n", applies_note());
        if (verbose)
        {
            for (std::string const& setting : earlier)
                hpx::util::format_to(
                    std::cout, "chunk: measured with {}\n", setting);
        }

        std::string json = report(pool_sizes, regions, runs, *rule, default_us,
            chunks_per_core, measured, run_of, times, costs, measured_chains,
            chain_run_of, chain_times, continuation_costs, table_times,
            without_work, sections);
        return area_result{
            HPX_MOVE(sections), HPX_MOVE(comments), HPX_MOVE(json)};
    }

    int chunk_child_main(int argc, char* argv[])
    {
        po::options_description const desc = child_options();
        hpx::local::init_params params;
        params.desc_cmdline = desc;

        return hpx::local::init(
            [argc, argv](po::variables_map& vm) {
                if (vm.count("chunk-verify"))
                {
                    namespace ex = hpx::execution::experimental;
                    std::string const prefix = child_line_prefix("chunk");
                    // the composition of the pool, whose section comes
                    // before that of its size where the runtime reads values
                    // for compositions (the cores differ in kind)
                    std::string composition = "-";
                    if (ex::detail::has_executor_compositions())
                    {
                        composition = ex::detail::composition_name(
                            ex::detail::get_pool_composition(
                                ex::get_processing_units_mask(
                                    hpx::execution::parallel_executor())));
                    }
                    verify_executor(hpx::execution::parallel_executor(),
                        "parallel", prefix, composition);
                    {
                        ex::fork_join_executor const exec;
                        verify_executor(exec, "fork_join", prefix, composition);
                    }
                    {
                        ex::suspending_fork_join_executor const exec;
                        verify_executor(
                            exec, "suspending_fork_join", prefix, composition);
                    }
                    // the shared executor reads the suspending
                    // executor's entries
                    verify_executor(ex::shared_suspending_fork_join_executor(),
                        "suspending_fork_join", prefix, composition);
                    std::cout << std::flush;
                    return hpx::local::finalize();
                }

                if (vm.count("chunk-table"))
                {
                    std::string const prefix = child_line_prefix("chunk");
                    print_earlier_settings(argc, argv, prefix);
                    tuning::chunk_table_options table_options;
                    table_options.repeats = vm["repeats"].as<std::size_t>();
                    for (tuning::table_shape_time const& t :
                        tuning::measure_table_times(table_options))
                    {
                        std::cout << prefix << tuning::to_line(t) << "\n";
                    }
                    std::cout << std::flush;
                    return hpx::local::finalize();
                }

                tuning::chunk_cost_options options;
                options.regions = vm["chunk-regions"].as<std::size_t>();
                options.repeats = vm["repeats"].as<std::size_t>();

                std::string const prefix = child_line_prefix("chunk");
                print_earlier_settings(argc, argv, prefix);
                for (tuning::region_time const& t :
                    tuning::measure_region_times(options))
                {
                    std::cout << prefix << tuning::to_line(t) << "\n";
                }

                tuning::continuation_options chain_options;
                chain_options.chains = vm["chunk-chains"].as<std::size_t>();
                chain_options.repeats = options.repeats;
                for (tuning::continuation_time const& t :
                    tuning::measure_continuation_times(chain_options))
                {
                    std::cout << prefix << tuning::to_line(t) << "\n";
                }
                std::cout << std::flush;
                return hpx::local::finalize();
            },
            argc, argv, params);
    }

    verify_result verify_chunk(verify_context const& context)
    {
        tuning::machine_description const& machine = context.context.machine;
        hpx::util::section file;
        file.read(context.file);

        std::vector<file_pool> pools = file_pools(file, machine.cores);
        if (pools.empty())
        {
            for (std::size_t const size : default_pool_sizes(machine))
                pools.push_back(file_pool{std::to_string(size), size});
        }
        std::size_t const pu_step = machine.cores == 0 ?
            1 :
            (std::max) (std::size_t(1), machine.pus / machine.cores);

        verify_result result;
        std::vector<std::string> items;
        for (file_pool const& pool : pools)
        {
            std::vector<std::string> args{
                hpx::util::format("--hpx:threads={}", pool.size),
                hpx::util::format("--hpx:pu-step={}", pu_step)};
            std::string const pool_name =
                hpx::util::format("{} workers", pool.size);
            args.push_back("--hpx:config=" + context.file);
            args.push_back("--chunk-verify");

            for (std::string const& line : run_child("chunk", args))
            {
                std::istringstream in(line);
                std::string tag, executor;
                std::int64_t runtime_ns = 0;
                int follows = 0;
                std::int64_t core_ns = 0;
                std::int64_t start_ns = 0;
                std::int64_t continuation_ns = 0;
                std::string runtime_table;
                std::string composition;
                if (!(in >> tag >> executor >> runtime_ns >> follows >>
                        core_ns >> start_ns >> continuation_ns >>
                        runtime_table >> composition) ||
                    tag != "verify")
                {
                    continue;
                }
                // the sections the runtime reads for the child's pool: that
                // of its composition (if it reads those), then its size's
                std::vector<std::string> lookup;
                if (composition != "-")
                    lookup.push_back(composition);
                lookup.push_back(pool.section);

                std::optional<std::int64_t> const expected =
                    file_value(file, executor, lookup, "min_chunk_time_us");
                double const runtime_us =
                    static_cast<double>(runtime_ns) / 1000.0;
                std::string const where =
                    hpx::util::format("{} on {}", executor, pool_name);

                // the costs the file gives, as the runtime takes them
                for (auto const& [key, runtime] :
                    {std::pair<std::string, std::int64_t>(
                         "core_cost_ns", core_ns),
                        std::pair<std::string, std::int64_t>(
                            "start_cost_ns", start_ns),
                        std::pair<std::string, std::int64_t>(
                            "continuation_cost_ns", continuation_ns)})
                {
                    std::optional<std::int64_t> const cost =
                        file_value(file, executor, lookup, key);
                    if (cost && std::abs(*cost - runtime) > 1)
                    {
                        result.failures.push_back(hpx::util::format(
                            "{}: the runtime uses {} = {}, the file says {}",
                            where, key, runtime, *cost));
                    }
                }

                // the table the file gives, as the runtime takes it
                std::vector<std::string> invalid;
                std::string const file_table =
                    table_text_of_file(file, executor, lookup, invalid);
                for (std::string const& entry : invalid)
                {
                    result.failures.push_back(hpx::util::format(
                        "{}: {} is not a table of cores by work the runtime "
                        "reads (<work in us>:<cores>, in increasing work up "
                        "to 1000000 us), it is ignored",
                        where, entry));
                }
                if (file_table != runtime_table)
                {
                    result.failures.push_back(hpx::util::format(
                        "{}: the runtime uses the table of cores by work {} "
                        "(ps:cores), the file says {}",
                        where, runtime_table, file_table));
                }

                bool const holds =
                    (!expected || std::abs(*expected - runtime_ns) <= 1) &&
                    follows == 1;

                std::string const expected_us = expected ?
                    number(static_cast<double>(*expected) / 1000.0) :
                    std::string();
                result.lines.push_back(hpx::util::format("{}: {} us{}{}", where,
                    number(runtime_us),
                    expected ?
                        hpx::util::format(" (the file: {} us)", expected_us) :
                        std::string(" (the file gives none)"),
                    follows == 1 ? "" :
                                   ", task_size_chunk_size doesn't use it or "
                                   "the costs"));
                if (!holds)
                {
                    result.failures.push_back(hpx::util::format(
                        "{}: the runtime uses {} us{}{}", where,
                        number(runtime_us),
                        expected ? hpx::util::format(
                                       ", the file says {} us", expected_us) :
                                   std::string(),
                        follows == 1 ? "" :
                                       ", and task_size_chunk_size doesn't "
                                       "chunk by it and the costs"));
                }
                items.push_back(tuning::json_object(
                    {{"executor", tuning::json_string(executor)},
                        {"pool", tuning::json_string(pool.section)},
                        {"core_cost_ns", std::to_string(core_ns)},
                        {"start_cost_ns", std::to_string(start_ns)},
                        {"continuation_cost_ns",
                            std::to_string(continuation_ns)},
                        {"runtime_us", tuning::json_number(runtime_us)},
                        {"file_us",
                            expected ?
                                tuning::json_number(
                                    static_cast<double>(*expected) / 1000.0) :
                                "null"},
                        {"task_size_chunk_size_follows",
                            follows == 1 ? "true" : "false"},
                        {"holds", holds ? "true" : "false"}}));
            }
        }
        if (items.empty())
        {
            result.failures.push_back("no child reported its executors");
        }
        result.report =
            tuning::json_object({{"executors", tuning::json_array(items)}});
        return result;
    }
}    // namespace hpx_tune

// after the idle area (0), as its children start the HPX runtime
HPX_TUNE_REGISTER_AREA(chunk,
    hpx_tune::area{"chunk",
        "tune the minimal run time of a chunk of each executor", 10,
        &hpx_tune::chunk_options, &hpx_tune::tune_chunk,
        &hpx_tune::chunk_child_main, &hpx_tune::verify_chunk})
