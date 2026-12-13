//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The memory rates of one core: the footprints and the shared level on
// made-up caches, the rates chosen from made-up runs and the settings they
// give (so that the values are known), the lines a child writes, and short
// measurements on the calling core.

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tuning.hpp>

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tuning = hpx::tuning;

namespace {

    // a machine with private L1 and L2 and an L3 shared by 8 cores
    std::vector<tuning::cache_level> const caches = {{1, 48 << 10, 64, 1, 2},
        {2, 2 << 20, 64, 1, 2}, {3, 32 << 20, 64, 8, 16}};

    tuning::memory_rate rate(bool const in_place, int const level,
        std::size_t const bytes, double const median)
    {
        tuning::memory_rate r{in_place, level, bytes, {}};
        r.rate.count = 3;
        r.rate.min = median - 1.0;
        r.rate.median = median;
        r.rate.max = median + 1.0;
        return r;
    }

    std::optional<std::string> value_of(
        std::vector<tuning::tuned_setting> const& settings,
        std::string const& key)
    {
        for (tuning::tuned_setting const& s : settings)
        {
            if (s.key == key)
                return s.value;
        }
        return std::nullopt;
    }

    void check_levels()
    {
        HPX_TEST(tuning::memory_level_name(0) == "memory");
        HPX_TEST(tuning::memory_level_name(3) == "l3");
        HPX_TEST(tuning::memory_rate_key(3, false) ==
            "hpx.task_size_chunk_size.copy_bytes_per_ns_l3");
        HPX_TEST(tuning::memory_rate_key(0, true) ==
            "hpx.task_size_chunk_size.in_place_bytes_per_ns_memory");

        // the last level up to L3, if shared; none if it is a core's own
        HPX_TEST_EQ(tuning::shared_cache_level(caches).level, 3);
        std::vector<tuning::cache_level> const private_only = {
            {1, 48 << 10, 64, 1, 1}, {2, 2 << 20, 64, 1, 1}};
        HPX_TEST_EQ(tuning::shared_cache_level(private_only).level, 0);
        HPX_TEST_EQ(tuning::shared_cache_level({}).level, 0);

        // inside a level, outside the one below: half the level, at most
        // four times the level below; memory four times the largest cache
        std::vector<tuning::memory_footprint> const fps =
            tuning::memory_footprints(caches);
        HPX_TEST_EQ(fps.size(), std::size_t(4));
        HPX_TEST_EQ(fps[0].level, 1);
        HPX_TEST_EQ(fps[0].bytes, std::size_t(24) << 10);
        HPX_TEST_EQ(fps[1].level, 2);
        HPX_TEST_EQ(fps[1].bytes, std::size_t(192) << 10);
        HPX_TEST_EQ(fps[2].level, 3);
        HPX_TEST_EQ(fps[2].bytes, std::size_t(8) << 20);
        HPX_TEST_EQ(fps[2].cores, std::size_t(8));
        HPX_TEST_EQ(fps[3].level, 0);
        HPX_TEST_EQ(fps[3].bytes, std::size_t(128) << 20);

        // no caches: memory only, 512 MB
        std::vector<tuning::memory_footprint> const none =
            tuning::memory_footprints({});
        HPX_TEST_EQ(none.size(), std::size_t(1));
        HPX_TEST_EQ(none[0].bytes, std::size_t(512) << 20);
    }

    void check_choice_and_settings()
    {
        // three runs: the median of their medians per level and kernel
        std::vector<std::vector<tuning::memory_rate>> const runs = {
            {rate(false, 3, 1, 30.0), rate(true, 3, 1, 50.0),
                rate(false, 0, 1, 10.0), rate(true, 0, 1, 20.0),
                rate(false, 1, 1, 90.0)},
            {rate(false, 3, 1, 34.0), rate(true, 3, 1, 52.0),
                rate(false, 0, 1, 12.4), rate(true, 0, 1, 22.0),
                rate(false, 1, 1, 95.0)},
            {rate(false, 3, 1, 31.0), rate(true, 3, 1, 5000.0),
                rate(false, 0, 1, 11.0), rate(true, 0, 1, 21.0),
                rate(false, 1, 1, 99.0)}};
        std::map<int, double> const copy =
            tuning::median_memory_rates(runs, false);
        std::map<int, double> const in_place =
            tuning::median_memory_rates(runs, true);
        HPX_TEST_EQ(copy.at(3), 31.0);
        HPX_TEST_EQ(copy.at(0), 11.0);
        HPX_TEST_EQ(copy.at(1), 95.0);
        HPX_TEST_EQ(in_place.at(3), 52.0);
        HPX_TEST_EQ(in_place.at(0), 21.0);
        HPX_TEST(in_place.count(1) == 0);

        // the shared level and memory become settings, whole bytes per ns;
        // L1 is a choice, not a setting
        std::vector<tuning::memory_footprint> const fps =
            tuning::memory_footprints(caches);
        tuning::memory_settings const derived =
            tuning::derive_memory_settings(fps, 3, 3, copy, in_place);
        std::string const p = "hpx.task_size_chunk_size.";
        HPX_TEST(
            value_of(derived.settings, p + "copy_bytes_per_ns_l3") == "31");
        HPX_TEST(
            value_of(derived.settings, p + "in_place_bytes_per_ns_l3") == "52");
        HPX_TEST(
            value_of(derived.settings, p + "copy_bytes_per_ns_memory") == "11");
        HPX_TEST(value_of(derived.settings,
                     p + "in_place_bytes_per_ns_memory") == "21");
        HPX_TEST(value_of(derived.settings, p + "copy_bytes_per_ns") == "11");
        HPX_TEST(!value_of(derived.settings, p + "copy_bytes_per_ns_l1"));
        HPX_TEST_EQ(derived.settings.size(), std::size_t(5));
        for (tuning::tuned_setting const& s : derived.settings)
            HPX_TEST(!s.reason.empty());

        std::size_t written = 0;
        for (tuning::memory_choice const& c : derived.choices)
        {
            HPX_TEST_EQ(c.written, c.level == 0 || c.level == 3);
            written += c.written ? 1 : 0;
        }
        HPX_TEST_EQ(derived.choices.size(), std::size_t(5));
        HPX_TEST_EQ(written, std::size_t(4));

        // rates outside 1 to 4096 are clamped; the default 16 is marked
        tuning::memory_settings const clamped = tuning::derive_memory_settings(
            fps, 3, 1, {{3, 0.2}, {0, 16.4}}, {{3, 9000.0}, {0, 16.0}});
        HPX_TEST(value_of(clamped.settings, p + "copy_bytes_per_ns_l3") == "1");
        HPX_TEST(value_of(clamped.settings, p + "in_place_bytes_per_ns_l3") ==
            "4096");
        for (tuning::tuned_setting const& s : clamped.settings)
        {
            if (s.key == p + "copy_bytes_per_ns")
                HPX_TEST(s.is_default);
            else
                HPX_TEST(!s.is_default);
        }

        // without a shared level only memory's rates are settings
        tuning::memory_settings const memory_only =
            tuning::derive_memory_settings(fps, 0, 3, copy, in_place);
        HPX_TEST_EQ(memory_only.settings.size(), std::size_t(3));
    }

    void check_lines()
    {
        for (bool const in_place : {false, true})
        {
            tuning::memory_rate const r = rate(in_place, 3, 4096, 12.375);
            std::optional<tuning::memory_rate> const back =
                tuning::memory_rate_from_line(tuning::to_line(r));
            HPX_TEST(back.has_value());
            if (back)
            {
                HPX_TEST_EQ(back->in_place, in_place);
                HPX_TEST_EQ(back->level, 3);
                HPX_TEST_EQ(back->bytes, std::size_t(4096));
                HPX_TEST_EQ(back->rate.median, 12.375);
                HPX_TEST_EQ(back->rate.min, 11.375);
                HPX_TEST_EQ(back->rate.max, 13.375);
            }
        }
        HPX_TEST(
            !tuning::memory_rate_from_line("verify 4096 16 16").has_value());
        HPX_TEST(!tuning::memory_rate_from_line("rate 3").has_value());
    }

    // short measurements on this core
    void check_measurements()
    {
        tuning::summary const copy = tuning::measure_copy_rate(1 << 20, 3);
        HPX_TEST_EQ(copy.count, std::size_t(3));
        HPX_TEST(copy.median > 0.0);
        tuning::summary const in_place =
            tuning::measure_in_place_rate(1 << 20, 3);
        HPX_TEST_EQ(in_place.count, std::size_t(3));
        HPX_TEST(in_place.median > 0.0);

        // both kernels of each footprint, in the order asked for
        std::vector<tuning::memory_footprint> const fps = {
            {3, 0, 0, 1 << 20}, {0, 0, 0, 2 << 20}};
        for (bool const in_place_first : {false, true})
        {
            std::vector<tuning::memory_rate> const rates =
                tuning::measure_memory_rates(fps, 3, in_place_first);
            HPX_TEST_EQ(rates.size(), std::size_t(4));
            if (rates.size() == 4)
            {
                HPX_TEST_EQ(rates[0].level, 3);
                HPX_TEST_EQ(rates[0].in_place, in_place_first);
                HPX_TEST_EQ(rates[1].in_place, !in_place_first);
                HPX_TEST_EQ(rates[2].level, 0);
                HPX_TEST_EQ(rates[3].bytes, std::size_t(2 << 20));
            }
            for (tuning::memory_rate const& r : rates)
                HPX_TEST(r.rate.median > 0.0);
        }
    }
}    // namespace

int hpx_main()
{
    check_levels();
    check_choice_and_settings();
    check_lines();
    check_measurements();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
