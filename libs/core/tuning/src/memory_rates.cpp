//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/tuning/memory_rates.hpp>
#include <hpx/tuning/statistics.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace hpx::tuning {

    // The rate of a copy of half of the footprint to the other half on
    // this core, in bytes copied per nanosecond: the median of repeats
    // samples, each copying at least 64 MB in total.
    summary measure_copy_rate(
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
        auto const warm_until =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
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
        return summarize(HPX_MOVE(rates));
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
    summary measure_in_place_rate(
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
        auto const warm_until =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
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
        return summarize(HPX_MOVE(rates));
    }

    namespace {

        // the levels task_size_chunk_size has entries for
    }    // namespace

    std::string memory_level_name(int const level)
    {
        return level == 0 ? "memory" : "l" + std::to_string(level);
    }

    std::string memory_rate_key(int const level, bool const in_place)
    {
        return std::string("hpx.task_size_chunk_size.") +
            (in_place ? "in_place_bytes_per_ns_" : "copy_bytes_per_ns_") +
            memory_level_name(level);
    }

    cache_level shared_cache_level(std::vector<cache_level> const& caches)
    {
        for (int level = max_memory_level; level >= 1; --level)
        {
            for (cache_level const& c : caches)
            {
                if (c.level == level && c.size != 0 && c.cores != 0)
                    return c.cores > 1 ? c : cache_level{};
            }
        }
        return {};
    }

    std::vector<memory_footprint> memory_footprints(
        std::vector<cache_level> const& caches)
    {
        std::vector<memory_footprint> result;
        std::size_t below = 0;
        std::size_t largest = 0;
        for (cache_level const& c : caches)
        {
            largest = (std::max) (largest, c.size);
            if (c.level > max_memory_level || c.cores == 0)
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

    std::vector<memory_rate> measure_memory_rates(
        std::vector<memory_footprint> const& footprints,
        std::size_t const repeats, bool const in_place_first)
    {
        std::vector<memory_rate> rates;
        for (memory_footprint const& f : footprints)
        {
            for (int i = 0; i != 2; ++i)
            {
                bool const in_place = (i == 0) == in_place_first;
                rates.push_back({in_place, f.level, f.bytes,
                    in_place ? measure_in_place_rate(f.bytes, repeats) :
                               measure_copy_rate(f.bytes, repeats)});
            }
        }
        return rates;
    }

    std::string to_line(memory_rate const& rate)
    {
        std::ostringstream os;
        os << std::setprecision(17) << (rate.in_place ? "in_place " : "rate ")
           << rate.level << ' ' << rate.bytes << ' ' << rate.rate.min << ' '
           << rate.rate.median << ' ' << rate.rate.max;
        return os.str();
    }

    std::optional<memory_rate> memory_rate_from_line(std::string const& line)
    {
        std::istringstream in(line);
        std::string tag;
        memory_rate rate;
        if (!(in >> tag >> rate.level >> rate.bytes >> rate.rate.min >>
                rate.rate.median >> rate.rate.max) ||
            (tag != "rate" && tag != "in_place"))
        {
            return std::nullopt;
        }
        rate.in_place = tag == "in_place";
        return rate;
    }

    std::map<int, double> median_memory_rates(
        std::vector<std::vector<memory_rate>> const& runs, bool const in_place)
    {
        std::map<int, std::vector<double>> medians;
        for (std::vector<memory_rate> const& run : runs)
        {
            for (memory_rate const& r : run)
            {
                if (r.in_place == in_place)
                    medians[r.level].push_back(r.rate.median);
            }
        }
        std::map<int, double> chosen;
        for (auto& [level, values] : medians)
            chosen[level] = summarize(HPX_MOVE(values)).median;
        return chosen;
    }

    memory_settings derive_memory_settings(
        std::vector<memory_footprint> const& footprints, int const shared_level,
        std::size_t const runs, std::map<int, double> const& copy,
        std::map<int, double> const& in_place)
    {
        std::string const on = "on one core";
        memory_settings result;
        for (memory_footprint const& f : footprints)
        {
            bool const used = f.level == 0 || f.level == shared_level;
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
            for (bool const changes : {false, true})
            {
                std::map<int, double> const& m = changes ? in_place : copy;
                auto const it = m.find(f.level);
                if (it == m.end())
                    continue;
                auto const rounded =
                    static_cast<std::size_t>(std::llround(it->second));
                std::size_t const rate =
                    (std::clamp) (rounded, std::size_t(1), std::size_t(4096));
                std::string const reason =
                    (changes ? "a change in place of " +
                                std::to_string(f.bytes) + " bytes " :
                               "a copy of " + std::to_string(f.bytes / 2) +
                                " bytes ") +
                    on + ", " + where;
                if (used)
                {
                    result.settings.push_back(
                        {memory_rate_key(f.level, changes),
                            std::to_string(rate), reason, false});
                    if (f.level == 0 && !changes)
                    {
                        result.settings.push_back(
                            {std::string(
                                 "hpx.task_size_chunk_size.copy_bytes_per_ns"),
                                std::to_string(rate),
                                "the rate for data in memory, as the default "
                                "means",
                                rate == 16});
                    }
                }
                result.choices.push_back(
                    {f.level, changes, it->second, reason, used});
            }
        }
        return result;
    }
}    // namespace hpx::tuning
