//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/tuning/idle_settings.hpp>
#include <hpx/tuning/microbenchmarks.hpp>
#include <hpx/tuning/statistics.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace hpx::tuning {

    double shortest_sleep_us(std::vector<timed_wait> const& waits) noexcept
    {
        auto const it = std::min_element(waits.begin(), waits.end(),
            [](timed_wait const& lhs, timed_wait const& rhs) {
                return lhs.requested_us < rhs.requested_us;
            });
        return it == waits.end() ? 0.0 : it->actual_us.median;
    }

    double wake_cost_us(wake_cost const& wake) noexcept
    {
        return (
            std::max) (wake.asleep_us.median - wake.spinning_us.median, 0.0);
    }

    namespace {

        // settings are whole microseconds
        std::string microseconds(double const us)
        {
            return std::to_string(std::llround(us));
        }

        // a setting in microseconds; it is HPX's default if it is written
        // as the default is
        tuned_setting microseconds_setting(std::string key, double const us,
            std::string reason, double const default_us)
        {
            std::string value = microseconds(us);
            bool const is_default = value == microseconds(default_us);
            return tuned_setting{
                HPX_MOVE(key), HPX_MOVE(value), HPX_MOVE(reason), is_default};
        }
    }    // namespace

    std::vector<tuned_setting> derive_idle_settings(
        idle_measurements const& measured, idle_rule_options const& options)
    {
        std::vector<tuned_setting> settings;

        double const sleep = shortest_sleep_us(measured.timed_waits);
        double const wake = wake_cost_us(measured.wake);
        bool const have_sleep = sleep > 0.0;

        // the longest step: at least as long as the shortest sleep; with a
        // coarse timer (a shortest sleep longer than the default longest
        // step) rounded up to whole milliseconds, as the sleep is then the
        // timer's tick as one run sees it, and two runs on the same machine
        // should write the same value
        bool const coarse_timer =
            have_sleep && sleep > options.default_max_backoff_us;
        double const max_backoff = coarse_timer ?
            std::ceil(sleep / 1000.0) * 1000.0 :
            (std::max) (options.default_max_backoff_us, std::ceil(sleep));
        std::string max_reason = "no timed waits measured";
        if (coarse_timer)
        {
            max_reason = hpx::util::format(
                "shortest sleep {:.1f} us, rounded up to whole milliseconds "
                "(a coarse timer)",
                sleep);
        }
        else if (have_sleep)
        {
            max_reason = hpx::util::format("shortest sleep {:.1f} us", sleep);
        }
        if (have_sleep && measured.timer_resolution_us > 0.0)
        {
            max_reason +=
                hpx::util::format(", under a timer resolution of {:.1f} us",
                    measured.timer_resolution_us);
        }
        settings.push_back(microseconds_setting("hpx.max_idle_backoff_time",
            max_backoff, HPX_MOVE(max_reason), options.default_max_backoff_us));

        // the spin: the shortest sleep, at least the cost of a wake up, at
        // most the longest step
        double spin = options.default_spin_us;
        std::string reason = "no timed waits measured";
        if (coarse_timer)
        {
            // A coarse timer (Windows: a timed wait lasts the 15.6 ms tick):
            // the shortest sleep says how long an idle worker stays asleep,
            // not how soon new work reaches it, as a notification wakes it
            // after about the wake cost. Spinning that long would keep every
            // idle worker busy for little latency, so the spin stays HPX's
            // default.
            reason = hpx::util::format(
                "shortest sleep {:.1f} us is longer than the default longest "
                "step ({:.0f} us), a coarse timer; wake cost {:.1f} us",
                sleep, options.default_max_backoff_us, wake);
        }
        else if (have_sleep)
        {
            spin = (std::min) ((std::max) (sleep, wake), max_backoff);
            spin = (std::max) (std::round(spin), 1.0);
            reason = hpx::util::format(
                "shortest sleep {:.1f} us, wake cost {:.1f} us", sleep, wake);
        }
        settings.push_back(microseconds_setting("hpx.min_idle_backoff_time",
            spin, HPX_MOVE(reason), options.default_spin_us));

        return settings;
    }

    idle_cap derive_idle_cap(std::vector<std::vector<double>> const& run_us,
        idle_cap_options const& options)
    {
        idle_cap result;
        result.child_p90_us.reserve(run_us.size());
        for (std::vector<double> const& workers : run_us)
        {
            result.child_p90_us.push_back(
                workers.empty() ? 0.0 : summarize(workers).p90);
        }

        // the low state: the child with the smallest p90 of those that
        // measured a run
        result.low_child = result.child_p90_us.size();
        for (std::size_t i = 0; i != result.child_p90_us.size(); ++i)
        {
            double const p90 = result.child_p90_us[i];
            if (p90 > 0.0 &&
                (result.low_child == result.child_p90_us.size() ||
                    p90 < result.child_p90_us[result.low_child]))
            {
                result.low_child = i;
            }
        }

        if (result.low_child == result.child_p90_us.size())
        {
            result.setting = tuned_setting{"hpx.fast_idle_cap_time",
                microseconds(options.default_cap_us),
                run_us.empty() ? "no children ran" :
                                 "no run of fast idle rounds measured",
                true};
            return result;
        }

        double const low = result.child_p90_us[result.low_child];
        result.other_state = static_cast<std::size_t>(std::count_if(
            result.child_p90_us.begin(), result.child_p90_us.end(),
            [&](double const p90) { return p90 > options.margin * low; }));

        double const cap = (std::max) (std::round(options.margin * low), 1.0);
        std::string reason =
            hpx::util::format("{:g} x {:.1f} us, the p90 over {} workers of "
                              "the time of a full run of "
                              "fast idle rounds, in the fastest of {} children",
                options.margin, low, run_us[result.low_child].size(),
                run_us.size());
        if (result.other_state != 0)
        {
            reason +=
                hpx::util::format("; {} in a slower state", result.other_state);
        }
        result.setting = microseconds_setting("hpx.fast_idle_cap_time", cap,
            HPX_MOVE(reason), options.default_cap_us);
        return result;
    }

    idle_cap derive_idle_cap(std::vector<std::vector<double>> const& run_us,
        std::vector<std::vector<double>> const& uncapped_run_us,
        idle_cap_options const& options)
    {
        idle_cap result = derive_idle_cap(run_us, options);

        // what the children without a cap measured is reported whatever
        // follows from it
        result.uncapped_p90_us.reserve(uncapped_run_us.size());
        for (std::vector<double> const& workers : uncapped_run_us)
        {
            result.uncapped_p90_us.push_back(
                workers.empty() ? 0.0 : summarize(workers).p90);
        }
        if (uncapped_run_us.empty() ||
            result.low_child == result.child_p90_us.size())
        {
            // unchecked, or no cap from the runs under a cap anyway
            return result;
        }

        double const slowest = *std::max_element(
            result.uncapped_p90_us.begin(), result.uncapped_p90_us.end());

        double const low = result.child_p90_us[result.low_child];
        double const bound = options.slower_state_ratio * low;
        result.slower_state = static_cast<std::size_t>(std::count_if(
            result.uncapped_p90_us.begin(), result.uncapped_p90_us.end(),
            [&](double const p90) { return p90 > bound; }));

        if (slowest <= 0.0)
        {
            result.setting = tuned_setting{"hpx.fast_idle_cap_time",
                microseconds(options.default_cap_us),
                "no run of fast idle rounds measured without a cap, so no "
                "slower state seen",
                true};
        }
        else if (result.slower_state == 0)
        {
            result.setting = tuned_setting{"hpx.fast_idle_cap_time",
                microseconds(options.default_cap_us),
                hpx::util::format(
                    "no slower state: without a cap the p90 of a full run of "
                    "fast idle rounds is at most {:.1f} us in {} children, "
                    "within {:g} x {:.1f} us",
                    slowest, uncapped_run_us.size(), options.slower_state_ratio,
                    low),
                true};
        }
        else
        {
            result.setting.reason += hpx::util::format(
                "; without a cap {} of {} children in a slower state (p90 up "
                "to {:.1f} us)",
                result.slower_state, uncapped_run_us.size(), slowest);
        }
        return result;
    }
}    // namespace hpx::tuning
