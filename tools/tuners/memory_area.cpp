//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/init_runtime_local.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tuning.hpp>

#include "area.hpp"
#include "child.hpp"
#include "memory_area.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace po = hpx::program_options;
namespace tuning = hpx::tuning;

namespace hpx_tune {

    namespace {

        // a value with about three significant digits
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

        // the levels task_size_chunk_size has entries for
        constexpr int max_level = 3;

        std::string level_name(int const level)
        {
            return level == 0 ? "memory" : "l" + std::to_string(level);
        }

        std::string rate_key(int const level)
        {
            return "hpx.task_size_chunk_size.copy_bytes_per_ns_" +
                level_name(level);
        }

        std::string in_place_key(int const level)
        {
            return "hpx.task_size_chunk_size.in_place_bytes_per_ns_" +
                level_name(level);
        }

        // The level whose rate task_size_chunk_size takes for data in a
        // cache, as the runtime finds it: the last level up to L3 that the
        // topology describes, if more than one core shares it; 0 (none, all
        // data at the memory rate) if that level is a core's own.
        tuning::cache_level shared_level(
            std::vector<tuning::cache_level> const& caches)
        {
            for (int level = max_level; level >= 1; --level)
            {
                for (tuning::cache_level const& c : caches)
                {
                    if (c.level == level && c.size != 0 && c.cores != 0)
                        return c.cores > 1 ? c : tuning::cache_level{};
                }
            }
            return {};
        }

        // What is timed for each level: a copy that reads and writes the
        // footprint (half of it copied to the other half), and a change of
        // the footprint in place (each element read and written back), on
        // one core of an otherwise idle machine: a footprint inside the
        // level but outside the level below, four times the level below, at
        // most half of the level. Memory: four times the largest cache. Only
        // the shared level and memory are written as settings
        // (task_size_chunk_size takes a loop's rate from the shared level,
        // for the loop's whole footprint against the level's whole size,
        // else from memory); the private levels' rates are timed for the
        // report.
        struct footprint
        {
            int level;            // 0 for memory
            std::size_t size;     // the size of one cache of the level
            std::size_t cores;    // the cores that share one
            std::size_t bytes;    // the bytes the kernels read and write
        };

        std::vector<footprint> footprints(
            std::vector<tuning::cache_level> const& caches)
        {
            std::vector<footprint> result;
            std::size_t below = 0;
            std::size_t largest = 0;
            for (tuning::cache_level const& c : caches)
            {
                largest = (std::max) (largest, c.size);
                if (c.level > max_level || c.cores == 0)
                    continue;
                std::size_t bytes = c.size / 2;
                if (below != 0)
                    bytes = (std::min) (bytes, 4 * below);
                result.push_back({c.level, c.size, c.cores, bytes});
                below = c.size;
            }
            std::size_t const memory =
                largest == 0 ? std::size_t(512) << 20 : 4 * largest;
            result.push_back({0, 0, 0, memory});
            return result;
        }

        // the options a child of the memory area understands besides HPX's
        po::options_description child_options()
        {
            po::options_description desc(
                "Options of a child of the memory area");
            // clang-format off
            desc.add_options()
                ("child", po::value<std::string>(),
                    "run as a child of the given area")
                ("memory-footprint", po::value<std::vector<std::string>>(),
                    "<level>:<bytes> to time a copy and a change in place "
                    "of (repeatable)")
                ("repeats", po::value<std::size_t>()->default_value(21),
                    "the samples of each footprint")
                ("memory-verify",
                    "read back the rates task_size_chunk_size uses instead "
                    "of timing kernels (hpx_tune --check)")
                ("memory-in-place-first",
                    "time the change in place of each footprint before its "
                    "copy (the parent alternates the order between runs)")
                ("memory-probe", po::value<std::vector<std::size_t>>(),
                    "a loop's footprint in bytes to read back the rate of");
            // clang-format on
            return desc;
        }

        // The rate of a copy of half of the footprint to the other half on
        // this core, in bytes copied per nanosecond: the median of repeats
        // samples, each copying at least 64 MB in total.
        tuning::summary time_copy(
            std::size_t const footprint_bytes, std::size_t const repeats)
        {
            std::size_t const half =
                (std::max) (footprint_bytes / 2, std::size_t(64));
            std::vector<char> src(half, 1), dst(half, 0);
            std::size_t const copies =
                (std::max) (std::size_t(1), (std::size_t(64) << 20) / half);

            // warm up for 100 ms: touch both buffers, and let the core reach
            // its clock (after an idle machine the first copies run at a
            // fraction of the rate)
            auto const warm_until = std::chrono::steady_clock::now() +
                std::chrono::milliseconds(100);
            while (std::chrono::steady_clock::now() < warm_until)
            {
                for (std::size_t i = 0; i != copies; ++i)
                    std::memcpy(dst.data(), src.data(), half);
            }

            std::vector<double> rates;
            rates.reserve(repeats);
            for (std::size_t r = 0; r != repeats; ++r)
            {
                auto const start = std::chrono::steady_clock::now();
                for (std::size_t i = 0; i != copies; ++i)
                {
                    std::memcpy(dst.data(), src.data(), half);
                    // keep the copies from being merged
                    src[i % half] = static_cast<char>(dst[(i + 1) % half] + 1);
                }
                std::chrono::duration<double, std::nano> const elapsed =
                    std::chrono::steady_clock::now() - start;
                rates.push_back(static_cast<double>(half) *
                    static_cast<double>(copies) /
                    (std::max) (elapsed.count(), 1.0));
            }
            return tuning::summarize(HPX_MOVE(rates));
        }

        // The rate of a change of the footprint in place on this core (each
        // 8-byte element read, incremented and written back, as replace or
        // transform into its input do), in bytes changed per nanosecond: as
        // for a copy, half of the bytes read and written, so that the two
        // rates compare. A loop that writes the elements it reads skips the
        // read for ownership of a separate output, so where the data is in
        // a shared cache or in memory it runs faster than a copy of the same
        // footprint. The median of repeats samples, each changing at least
        // 64 MB in total.
        tuning::summary time_in_place(
            std::size_t const footprint_bytes, std::size_t const repeats)
        {
            std::size_t const elements =
                (std::max) (footprint_bytes / sizeof(std::uint64_t),
                    std::size_t(8));
            std::size_t const bytes = elements * sizeof(std::uint64_t);
            std::vector<std::uint64_t> data(elements, 1);
            std::size_t const passes =
                (std::max) (std::size_t(1), (std::size_t(64) << 20) / bytes);
            // one range: a transform into its input would make the
            // vectorizer's overlap check fall back to scalar code
            auto const change = [&] {
                std::for_each(
                    data.begin(), data.end(), [](std::uint64_t& v) { v += 1; });
            };

            // warm up for 100 ms, as for a copy
            auto const warm_until = std::chrono::steady_clock::now() +
                std::chrono::milliseconds(100);
            while (std::chrono::steady_clock::now() < warm_until)
            {
                for (std::size_t i = 0; i != passes; ++i)
                    change();
            }

            std::vector<double> rates;
            rates.reserve(repeats);
            for (std::size_t r = 0; r != repeats; ++r)
            {
                auto const start = std::chrono::steady_clock::now();
                for (std::size_t i = 0; i != passes; ++i)
                {
                    change();
                    // keep the passes from being merged
                    data[i % elements] = data[(i + 1) % elements] + 1;
                }
                std::chrono::duration<double, std::nano> const elapsed =
                    std::chrono::steady_clock::now() - start;
                rates.push_back(static_cast<double>(bytes) *
                    static_cast<double>(passes) /
                    (std::max) (elapsed.count(), 1.0));
            }
            return tuning::summarize(HPX_MOVE(rates));
        }

        // "<level>:<bytes>"
        std::pair<int, std::size_t> parse_pair(std::string const& text)
        {
            auto const colon = text.find(':');
            if (colon == std::string::npos)
                throw std::invalid_argument(
                    "expected <level>:<bytes>: " + text);
            return {std::stoi(text.substr(0, colon)),
                static_cast<std::size_t>(std::stoull(text.substr(colon + 1)))};
        }

        // a child's line: "rate <level> <bytes> <min> <median> <max>" for a
        // copy, "in_place <level> ..." for a change in place
        struct child_rate
        {
            bool in_place = false;
            int level = 0;
            std::size_t bytes = 0;
            tuning::summary rate;
        };

        // per level the median of the runs' medians of one kernel
        std::map<int, double> choose(std::vector<footprint> const& fps,
            std::vector<std::vector<child_rate>> const& all,
            bool const in_place)
        {
            std::map<int, double> chosen;
            for (footprint const& f : fps)
            {
                std::vector<double> medians;
                for (std::vector<child_rate> const& run : all)
                    for (child_rate const& c : run)
                        if (c.level == f.level && c.in_place == in_place)
                            medians.push_back(c.rate.median);
                if (!medians.empty())
                    chosen[f.level] = tuning::summarize(medians).median;
            }
            return chosen;
        }

        std::string report(std::vector<footprint> const& fps, int const shared,
            std::size_t const runs, std::vector<std::string> const& orders,
            std::vector<std::vector<child_rate>> const& all,
            std::map<int, double> const& chosen,
            std::map<int, double> const& chosen_in_place,
            std::vector<tuning::ini_section> const& sections)
        {
            std::vector<std::string> levels;
            for (footprint const& f : fps)
            {
                // the runs and the median between them of one kernel
                auto const kernel = [&](bool const in_place) {
                    std::vector<std::string> per_run;
                    std::vector<double> medians;
                    for (std::vector<child_rate> const& run : all)
                    {
                        for (child_rate const& c : run)
                        {
                            if (c.level == f.level && c.in_place == in_place)
                            {
                                per_run.push_back(tuning::to_json(c.rate));
                                medians.push_back(c.rate.median);
                            }
                        }
                    }
                    return std::make_pair(tuning::json_array(per_run),
                        tuning::to_json(tuning::summarize(medians)));
                };
                auto const value = [&](std::map<int, double> const& m) {
                    auto const it = m.find(f.level);
                    return it == m.end() ? std::string("null") :
                                           tuning::json_number(it->second);
                };
                auto const [copy_runs, copy_medians] = kernel(false);
                auto const [in_place_runs, in_place_medians] = kernel(true);
                levels.push_back(tuning::json_object(
                    {{"level", tuning::json_string(level_name(f.level))},
                        {"size_bytes",
                            f.level == 0 ? "null" : std::to_string(f.size)},
                        {"cores_sharing",
                            f.level == 0 ? "null" : std::to_string(f.cores)},
                        {"footprint_bytes", std::to_string(f.bytes)},
                        {"used_by_hpx",
                            f.level == 0 || f.level == shared ? "true" :
                                                                "false"},
                        {"runs", copy_runs},
                        {"medians_between_runs", copy_medians},
                        {"bytes_per_ns", value(chosen)},
                        {"in_place_runs", in_place_runs},
                        {"in_place_medians_between_runs", in_place_medians},
                        {"in_place_bytes_per_ns", value(chosen_in_place)}}));
            }
            std::vector<std::string> settings;
            for (tuning::ini_section const& s : sections)
            {
                for (tuning::tuned_setting const& setting : s.settings)
                {
                    settings.push_back(tuning::json_object(
                        {{"key", tuning::json_string(setting.key)},
                            {"value", tuning::json_string(setting.value)},
                            {"reason", tuning::json_string(setting.reason)}}));
                }
            }
            return tuning::json_object({{"runs", std::to_string(runs)},
                {"run_orders", tuning::json_array(orders)},
                {"shared_level",
                    shared == 0 ? "null" :
                                  tuning::json_string(level_name(shared))},
                {"levels", tuning::json_array(levels)},
                {"settings", tuning::json_array(settings)}});
        }

        // the cache entries of the fingerprint (compared: a file from a
        // machine with other caches has other rates)
        void add_fingerprint(tuning::machine_description const& machine,
            tuning::host_fingerprint& fingerprint)
        {
            std::size_t line_size = 0;
            for (tuning::cache_level const& c : machine.caches)
            {
                if (c.level > max_level)
                    continue;
                fingerprint.add("memory_cache_l" + std::to_string(c.level),
                    std::to_string(c.size));
                if (line_size == 0)
                    line_size = c.line_size;
            }
            if (line_size != 0)
                fingerprint.add("memory_line_size", std::to_string(line_size));
        }
    }    // namespace

    po::options_description memory_options()
    {
        po::options_description desc("Options of the memory area");
        // clang-format off
        desc.add_options()
            ("memory-runs", po::value<std::size_t>()->default_value(3),
                "how many children time the copies and the changes in place, "
                "one after the other; the median of their rates is used");
        // clang-format on
        return desc;
    }

    area_result tune_memory(area_context const& context)
    {
        tuning::machine_description const& machine = context.machine;
        std::size_t const runs = context.vm["memory-runs"].as<std::size_t>();
        if (runs == 0)
            throw std::invalid_argument("--memory-runs: must be at least 1");

        // the kernels run on the first processing unit, whose caches HPX
        // takes for the rates
        int const shared = shared_level(machine.caches).level;

        std::vector<footprint> const fps = footprints(machine.caches);
        std::vector<std::string> args = {"--hpx:threads=1", "--hpx:pu-offset=0",
            "--repeats=" + std::to_string(context.options.repeats)};
        for (footprint const& f : fps)
        {
            args.push_back("--memory-footprint=" + std::to_string(f.level) +
                ":" + std::to_string(f.bytes));
        }

        // the runs alternate which kernel each footprint times first, so
        // that the median between runs doesn't favor either by its position
        std::vector<std::vector<child_rate>> all;
        std::vector<std::string> orders;
        for (std::size_t run = 0; run != runs; ++run)
        {
            bool const in_place_first = run % 2 == 1;
            std::vector<std::string> run_args = args;
            if (in_place_first)
                run_args.push_back("--memory-in-place-first");
            orders.push_back(tuning::json_string(
                in_place_first ? "in_place_first" : "copy_first"));

            std::vector<child_rate> rates;
            for (std::string const& line : run_child("memory", run_args))
            {
                std::istringstream in(line);
                std::string tag;
                child_rate c;
                if (in >> tag >> c.level >> c.bytes >> c.rate.min >>
                        c.rate.median >> c.rate.max &&
                    (tag == "rate" || tag == "in_place"))
                {
                    c.in_place = tag == "in_place";
                    rates.push_back(c);
                }
            }
            all.push_back(HPX_MOVE(rates));
        }

        std::map<int, double> const chosen = choose(fps, all, false);
        std::map<int, double> const chosen_in_place = choose(fps, all, true);
        if (chosen.find(0) == chosen.end() ||
            chosen_in_place.find(0) == chosen_in_place.end())
        {
            throw std::runtime_error(
                "the memory area's children reported no rate for memory");
        }

        std::string const on = "on one core";
        tuning::ini_section section{"hpx.task_size_chunk_size", {}};
        std::vector<std::string> comments;
        for (footprint const& f : fps)
        {
            bool const used = f.level == 0 || f.level == shared;
            std::string const where =
                (f.level == 0 ? std::string("in memory") :
                                "in L" + std::to_string(f.level) + " (" +
                            std::to_string(f.size) + " bytes, " +
                            (f.cores > 1 ? "shared by " +
                                        std::to_string(f.cores) + " cores" :
                                           std::string("a core's own")) +
                            ")") +
                ", median of " + std::to_string(runs) + " runs";

            // the copy, then the change in place
            for (bool const in_place : {false, true})
            {
                std::map<int, double> const& m =
                    in_place ? chosen_in_place : chosen;
                auto const it = m.find(f.level);
                if (it == m.end())
                    continue;
                auto const rounded =
                    static_cast<std::size_t>(std::llround(it->second));
                std::size_t const rate =
                    (std::clamp) (rounded, std::size_t(1), std::size_t(4096));
                std::string const reason =
                    (in_place ? "a change in place of " +
                                std::to_string(f.bytes) + " bytes " :
                                "a copy of " + std::to_string(f.bytes / 2) +
                                " bytes ") +
                    on + ", " + where;
                if (used)
                {
                    section.settings.push_back(
                        {in_place ? in_place_key(f.level) : rate_key(f.level),
                            std::to_string(rate), reason, false});
                    if (f.level == 0 && !in_place)
                    {
                        section.settings.push_back(
                            {"hpx.task_size_chunk_size.copy_bytes_per_ns",
                                std::to_string(rate),
                                "the rate for data in memory, as the default "
                                "means",
                                rate == 16});
                    }
                }
                comments.push_back("memory: " + level_name(f.level) +
                    (in_place ? ", in place: " : ": ") + number(it->second) +
                    " bytes per ns (" + reason +
                    (used ? std::string() :
                            "; not written: task_size_chunk_size takes the "
                            "rate of the shared last level and of memory "
                            "only") +
                    ")");
            }
        }
        add_fingerprint(machine, context.fingerprint);

        std::cout << "memory: " << section.settings.size() << " settings ("
                  << runs << " runs, " << on << ")\n";
        for (tuning::tuned_setting const& s : section.settings)
            std::cout << "  " << s.key << " = " << s.value << " (" << s.reason
                      << ")\n";
        if (context.verbose)
        {
            for (std::size_t run = 0; run != all.size(); ++run)
                for (child_rate const& c : all[run])
                    std::cout
                        << "memory: run " << run << ", " << level_name(c.level)
                        << (c.in_place ? " in place, " : ", ") << c.bytes
                        << " bytes: " << number(c.rate.median)
                        << " bytes per ns (" << number(c.rate.min) << " to "
                        << number(c.rate.max) << ")\n";
        }

        std::vector<tuning::ini_section> sections;
        if (!section.settings.empty())
            sections.push_back(section);
        std::string json = report(
            fps, shared, runs, orders, all, chosen, chosen_in_place, sections);
        return area_result{
            HPX_MOVE(sections), HPX_MOVE(comments), HPX_MOVE(json)};
    }

    int memory_child_main(int argc, char* argv[])
    {
        po::options_description const desc = child_options();
        hpx::local::init_params params;
        params.desc_cmdline = desc;

        return hpx::local::init(
            [](po::variables_map& vm) {
                std::string const prefix = child_line_prefix("memory");
                namespace exd = hpx::execution::experimental::detail;
                if (vm.count("memory-verify"))
                {
                    if (vm.count("memory-probe"))
                    {
                        for (std::size_t const bytes :
                            vm["memory-probe"].as<std::vector<std::size_t>>())
                        {
                            std::cout << prefix << "verify " << bytes << " "
                                      << exd::get_copy_bytes_per_ns(bytes)
                                      << " "
                                      << exd::get_in_place_bytes_per_ns(bytes)
                                      << "\n";
                        }
                    }
                    std::cout << std::flush;
                    return hpx::local::finalize();
                }

                std::size_t const repeats = vm["repeats"].as<std::size_t>();
                bool const in_place_first = vm.count("memory-in-place-first");
                if (vm.count("memory-footprint"))
                {
                    for (std::string const& s :
                        vm["memory-footprint"].as<std::vector<std::string>>())
                    {
                        auto const [level, bytes] = parse_pair(s);
                        auto const copy = [&, level = level, bytes = bytes] {
                            tuning::summary const rate =
                                time_copy(bytes, repeats);
                            std::cout << prefix << "rate " << level << " "
                                      << bytes << " " << rate.min << " "
                                      << rate.median << " " << rate.max << "\n";
                        };
                        auto const in_place = [&, level = level,
                                                  bytes = bytes] {
                            tuning::summary const rate =
                                time_in_place(bytes, repeats);
                            std::cout << prefix << "in_place " << level << " "
                                      << bytes << " " << rate.min << " "
                                      << rate.median << " " << rate.max << "\n";
                        };
                        if (in_place_first)
                        {
                            in_place();
                            copy();
                        }
                        else
                        {
                            copy();
                            in_place();
                        }
                    }
                }
                std::cout << std::flush;
                return hpx::local::finalize();
            },
            argc, argv, params);
    }

    verify_result verify_memory(verify_context const& context)
    {
        tuning::machine_description const& machine = context.context.machine;
        hpx::util::section file;
        file.read(context.file);

        // the runtime's rule: a loop whose whole footprint fits the shared
        // last level of the first processing unit gets that level's rates,
        // any other the memory rates; each copy rate falls back to
        // copy_bytes_per_ns, each in-place rate to the copy rate of its level
        tuning::cache_level const shared = shared_level(machine.caches);
        constexpr std::size_t any_footprint =
            (std::numeric_limits<std::size_t>::max)();
        std::vector<std::size_t> probes{1};
        if (shared.level != 0)
        {
            probes.push_back(shared.size);
            probes.push_back(shared.size + 1);
        }
        probes.push_back(any_footprint);

        std::vector<std::string> args = {"--hpx:threads=1", "--hpx:pu-offset=0",
            "--hpx:config=" + context.file, "--memory-verify"};
        for (std::size_t const bytes : probes)
            args.push_back("--memory-probe=" + std::to_string(bytes));

        // a rate the file gives, 0 if none (one the runtime doesn't take,
        // above 4096, fails the check)
        auto const entry = [&](std::string const& key) -> std::size_t {
            return file.has_entry(key) ? std::stoul(file.get_entry(key)) : 0;
        };
        std::size_t copy_rate =
            file.has_entry("hpx.task_size_chunk_size.copy_bytes_per_ns") ?
            std::stoul(
                file.get_entry("hpx.task_size_chunk_size.copy_bytes_per_ns")) :
            hpx::execution::experimental::detail::
                get_task_size_chunk_size_defaults()
                    .copy_bytes_per_ns;
        if (copy_rate == 0)
            copy_rate = 1;
        std::size_t const shared_rate =
            shared.level != 0 ? entry(rate_key(shared.level)) : 0;
        std::size_t const memory_rate = entry(rate_key(0));
        std::size_t const shared_in_place =
            shared.level != 0 ? entry(in_place_key(shared.level)) : 0;
        std::size_t const memory_in_place = entry(in_place_key(0));
        auto const expected_rate = [&](std::size_t const bytes) {
            if (shared_rate == 0 && memory_rate == 0)
                return copy_rate;
            if (shared.level != 0 && bytes <= shared.size)
                return shared_rate != 0 ? shared_rate : copy_rate;
            return memory_rate != 0 ? memory_rate : copy_rate;
        };
        auto const expected_in_place = [&](std::size_t const bytes) {
            std::size_t const in_place =
                shared.level != 0 && bytes <= shared.size ? shared_in_place :
                                                            memory_in_place;
            return in_place != 0 ? in_place : expected_rate(bytes);
        };

        verify_result result;
        std::vector<std::string> items;
        add_fingerprint(machine, context.context.fingerprint);
        for (std::string const& line : run_child("memory", args))
        {
            std::istringstream in(line);
            std::string tag;
            std::size_t bytes = 0;
            std::size_t runtime = 0;
            std::size_t runtime_in_place = 0;
            if (!(in >> tag >> bytes >> runtime >> runtime_in_place) ||
                tag != "verify")
            {
                continue;
            }
            std::size_t const expected = expected_rate(bytes);
            std::size_t const expected_ip = expected_in_place(bytes);
            bool const holds =
                expected == runtime && expected_ip == runtime_in_place;
            std::string const where = bytes == any_footprint ?
                std::string("any footprint") :
                "a footprint of " + std::to_string(bytes) + " bytes" +
                    (shared.level == 0           ? std::string() :
                            bytes <= shared.size ? " (fits the shared " +
                                level_name(shared.level) + ")" :
                                                   " (beyond the shared " +
                                level_name(shared.level) + ")");
            result.lines.push_back(where + ": " + std::to_string(runtime) +
                " bytes per ns, in place " + std::to_string(runtime_in_place) +
                " (the file: " + std::to_string(expected) + ", in place " +
                std::to_string(expected_ip) + ")");
            if (expected != runtime)
            {
                result.failures.push_back(where + ": the runtime uses " +
                    std::to_string(runtime) + " bytes per ns, the file says " +
                    std::to_string(expected));
            }
            if (expected_ip != runtime_in_place)
            {
                result.failures.push_back(where +
                    ": the runtime uses in place " +
                    std::to_string(runtime_in_place) +
                    " bytes per ns, the file says " +
                    std::to_string(expected_ip));
            }
            items.push_back(tuning::json_object(
                {{"footprint_bytes",
                     bytes == any_footprint ? "null" : std::to_string(bytes)},
                    {"runtime_bytes_per_ns", std::to_string(runtime)},
                    {"file_bytes_per_ns", std::to_string(expected)},
                    {"runtime_in_place_bytes_per_ns",
                        std::to_string(runtime_in_place)},
                    {"file_in_place_bytes_per_ns", std::to_string(expected_ip)},
                    {"holds", holds ? "true" : "false"}}));
        }
        if (items.empty())
            result.failures.push_back("the child reported no rate");

        // the entries of the other levels: accepted, not used
        std::vector<std::string> unused;
        for (int level = 1; level <= max_level; ++level)
        {
            if (level == shared.level)
                continue;
            bool listed = false;
            for (std::string const& key :
                {rate_key(level), in_place_key(level)})
            {
                if (!file.has_entry(key))
                    continue;
                if (!listed)
                {
                    unused.push_back(tuning::json_string(level_name(level)));
                    listed = true;
                }
                result.lines.push_back(key + " = " + file.get_entry(key) +
                    ": not used (task_size_chunk_size takes the rates of " +
                    (shared.level == 0 ? std::string("memory only") :
                                         "the shared " +
                                level_name(shared.level) + " and of memory") +
                    ")");
            }
        }
        result.report = tuning::json_object(
            {{"shared_level",
                 shared.level == 0 ?
                     "null" :
                     tuning::json_string(level_name(shared.level))},
                {"probes", tuning::json_array(items)},
                {"unused_levels", tuning::json_array(unused)}});
        return result;
    }
}    // namespace hpx_tune

// after the idle area (0), before the chunk area (10): its children start the
// HPX runtime, the chunk area's values don't depend on it
HPX_TUNE_REGISTER_AREA(memory,
    hpx_tune::area{"memory",
        "tune the rates at which a core copies data and changes it in place "
        "in its shared cache level and in memory",
        5, &hpx_tune::memory_options, &hpx_tune::tune_memory,
        &hpx_tune::memory_child_main, &hpx_tune::verify_memory})
