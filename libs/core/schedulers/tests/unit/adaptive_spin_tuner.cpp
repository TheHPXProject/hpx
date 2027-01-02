//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The adaptive-spin tuner sets the spin time of each worker
// (hpx.min_idle_backoff_time) from how long its idle periods were, counted by
// the local-priority-tuned-fifo scheduler by the step of the idle backoff in
// which a spin found work or a notification woke up a sleeping worker (see
// scheduler_step_counter). The cost model chooses the spin that is cheapest
// for the periods seen; with only long idle periods the tuner stops
// spinning.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace policies = hpx::threads::policies;
using tuner = policies::adaptive_spin_tuner;
using periods_type =
    std::array<std::uint32_t, policies::scheduler_tuning_counters::steps>;

int argc_ = 0;
char** argv_ = nullptr;

// the default of hpx.min_idle_backoff_time
constexpr float configured_spin_time_default = 50.0f;

// the steps of a spin time and the spin time of a number of steps
void test_spin_steps()
{
    // step i lasts 2^i us and is spun if that is shorter than the spin time
    HPX_TEST_EQ(tuner::steps_of_spin_time(0.0f), 0u);
    HPX_TEST_EQ(tuner::steps_of_spin_time(1.0f), 0u);
    HPX_TEST_EQ(tuner::steps_of_spin_time(1.5f), 1u);
    HPX_TEST_EQ(tuner::steps_of_spin_time(2.0f), 1u);
    // the default of hpx.min_idle_backoff_time spins 1, 2, 4, 8, 16 and 32 us
    HPX_TEST_EQ(tuner::steps_of_spin_time(50.0f), 6u);

    for (std::uint32_t steps = 0; steps <= tuner::max_spin_steps; ++steps)
    {
        HPX_TEST_EQ(
            tuner::steps_of_spin_time(tuner::spin_time_of_steps(steps)), steps);
    }
}

// what the tuned rules count for the events of the idle backoff
void test_step_events()
{
    using policies::idle_spin_end;
    using policies::scheduler_counter;
    using policies::scheduler_step_counter;
    constexpr std::size_t last = policies::scheduler_tuning_counters::steps - 1;

    policies::tuned_scheduling_rules const rules(2);
    auto const& counters = rules.counters();

    // spins that found work are counted by their step, spins that ran out
    // only in total
    rules.on_spin_end(0, 2, idle_spin_end::own_work);
    rules.on_spin_end(0, 2, idle_spin_end::work_to_steal);
    rules.on_spin_end(0, 3, idle_spin_end::ran_out);
    HPX_TEST_EQ(
        counters.get_step(0, scheduler_step_counter::spin_found_work, 2), 2u);
    HPX_TEST_EQ(
        counters.get_step(0, scheduler_step_counter::spin_found_work, 3), 0u);
    HPX_TEST_EQ(counters.get(0, scheduler_counter::idle_spin_own_work), 1u);
    HPX_TEST_EQ(
        counters.get(0, scheduler_counter::idle_spin_work_to_steal), 1u);
    HPX_TEST_EQ(counters.get(0, scheduler_counter::idle_spin_ran_out), 1u);

    // sleeps by their step, wake ups by a notification too; steps beyond
    // the last counter are counted with it
    rules.on_going_to_sleep(1, 6);
    rules.on_woken_up(1, 6, true);
    rules.on_going_to_sleep(1, 7);
    rules.on_woken_up(1, 7, false);
    rules.on_going_to_sleep(1, 20);
    rules.on_woken_up(1, 20, true);
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::going_to_sleep, 6), 1u);
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::going_to_sleep, 7), 1u);
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::going_to_sleep, last), 1u);
    HPX_TEST_EQ(counters.get_step(1, scheduler_step_counter::woken_up, 6), 1u);
    HPX_TEST_EQ(counters.get_step(1, scheduler_step_counter::woken_up, 7), 0u);
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::woken_up, last), 1u);
    HPX_TEST_EQ(counters.get(1, scheduler_counter::idle_wait_notified), 2u);
    HPX_TEST_EQ(counters.get(1, scheduler_counter::idle_wait_timed_out), 1u);

    // the sentinel's steps that found work, by their step, and all of its
    // steps, whether or not it found work
    rules.on_sentinel(1, 8, true);
    rules.on_sentinel(1, 8, false);
    rules.on_sentinel(1, 3, false);
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::sentinel_found_work, 8),
        1u);
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::sentinel_found_work, 3),
        0u);
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::sentinel_spun, 8), 2u);
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::sentinel_spun, 3), 1u);
    HPX_TEST_EQ(
        counters.get_step(0, scheduler_step_counter::sentinel_spun, 8), 0u);
    HPX_TEST_EQ(counters.get(1, scheduler_counter::idle_sentinel), 3u);

    // the other worker's counters and those of external threads are apart
    HPX_TEST_EQ(
        counters.get_step(1, scheduler_step_counter::spin_found_work, 2), 0u);
    HPX_TEST_EQ(counters.get_step(policies::scheduler_tuning_counters::external,
                    scheduler_step_counter::woken_up, 6),
        0u);

    HPX_TEST_EQ(std::string_view(policies::get_scheduler_step_counter_name(
                    scheduler_step_counter::spin_found_work)),
        std::string_view("spin_found_work"));
    HPX_TEST_EQ(std::string_view(policies::get_scheduler_step_counter_name(
                    scheduler_step_counter::woken_up)),
        std::string_view("woken_up"));
    HPX_TEST_EQ(std::string_view(policies::get_scheduler_step_counter_name(
                    scheduler_step_counter::sentinel_spun)),
        std::string_view("sentinel_spun"));
}

// the spin the cost model chooses for given idle periods
void test_cheapest_spin()
{
    constexpr float wake_cost = 50.0f;
    constexpr float spin_weight = 1.0f;

    // no periods: nothing to gain from spinning
    {
        periods_type periods{};
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, wake_cost, spin_weight), 0u);
    }

    // all periods end in the 4 us step (after three steps): spin through it,
    // not longer
    {
        periods_type periods{};
        periods[2] = 100;
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, wake_cost, spin_weight), 3u);
    }

    // all periods are long: don't spin
    {
        periods_type periods{};
        periods.back() = 100;
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, wake_cost, spin_weight), 0u);
    }

    // half short, half long: don't spin; after a short spin the long ones
    // would go through a timed wait in each of the later steps, without a
    // spin they sleep through one long period
    {
        periods_type periods{};
        periods[1] = 50;
        periods.back() = 50;
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, wake_cost, spin_weight), 0u);
    }

    // mostly short: spin long enough that the few long ones skip most of the
    // short timed waits
    {
        periods_type periods{};
        periods[1] = 50;
        periods.back() = 5;
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, wake_cost, spin_weight), 6u);
    }

    // periods of about 100 us: worth spinning only if waking up costs more
    {
        periods_type periods{};
        periods[7] = 100;    // the 128 us step, about 127 to 255 us
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, wake_cost, spin_weight), 0u);
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, 1000.0f, spin_weight), 8u);
        // a microsecond of spinning that counts double makes it not worth it
        HPX_TEST_EQ(tuner::cheapest_spin_steps(periods, 300.0f, 2.0f), 0u);
    }

    // never more than the given steps
    {
        periods_type periods{};
        periods[9] = 100;
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, 100000.0f, spin_weight, 4), 0u);
        HPX_TEST_EQ(
            tuner::cheapest_spin_steps(periods, 100000.0f, spin_weight), 10u);
    }

    // the cost of a spin: periods within it cost their length, the others
    // the spin and a wake-up for each step after it (one without a spin)
    {
        periods_type periods{};
        periods[0] = 2;                  // 0.5 us each
        periods[3] = 1;                  // 11 us
        constexpr double wake = 50.0;    // wake_cost
        HPX_TEST_EQ(
            tuner::spin_cost(periods, 0, wake_cost, spin_weight), 3.0 * wake);
        HPX_TEST_EQ(tuner::spin_cost(periods, 1, wake_cost, spin_weight),
            2 * 0.5 + 1.0 + 3 * wake);
        HPX_TEST_EQ(
            tuner::spin_cost(periods, 4, wake_cost, spin_weight), 1.0 + 11.0);
    }
}

// the cost of the timeline of rounds and steps (fast idle mode)
void test_timeline()
{
    constexpr float wake_cost = 50.0f;
    constexpr float spin_weight = 1.0f;
    constexpr double max_period = 1000.0;
    periods_type const none{};

    // without rounds (scale 0) it is spin_cost, for periods that end in the
    // steps of up to 512 us
    {
        periods_type periods{};
        periods[0] = 3;
        periods[2] = 5;
        periods[5] = 2;
        periods[9] = 7;
        for (std::uint32_t steps = 1; steps <= 10; ++steps)
        {
            double const timeline = tuner::settings_cost(periods, none, 6, 0.0f,
                steps, 0.0f, max_period, wake_cost, spin_weight);
            double const old =
                tuner::spin_cost(periods, steps, wake_cost, spin_weight);
            HPX_TEST_LT(std::abs(timeline - old), 1e-9 * old);
        }
    }

    // a period ends in the middle of where it was counted: the rounds
    // before step 2 last scale * 4 us, after 1 + 2 us of steps and
    // scale * 3 us of rounds before
    HPX_TEST_EQ(
        tuner::end_of_period(2, true, 6, 1.0f, max_period), 3.0 + 3.0 + 2.0);
    HPX_TEST_EQ(tuner::end_of_period(2, false, 6, 1.0f, max_period),
        3.0 + 3.0 + 4.0 + 2.0);

    // a worker without a spin runs the rounds before step 0 (scale * 1 us)
    // and then sleeps: its periods are counted by the time it slept, on the
    // ladder without rounds, and placed there after those rounds
    HPX_TEST_EQ(tuner::end_of_period(0, true, 0, 2.0f, max_period), 2.0 / 2);
    HPX_TEST_EQ(
        tuner::end_of_period(2, false, 0, 1.0f, max_period), 1.0 + 3.0 + 2.0);
    HPX_TEST_EQ(
        tuner::end_of_period(6, false, 0, 2.0f, max_period), 2.0 + 63.0 + 32.0);
    // after a sleep of max_period that ran out, rounds found the work: the
    // step of the ladder that 1000 us of idle time end in (step 9)
    HPX_TEST_EQ(tuner::end_of_period(9, true, 0, 2.0f, max_period),
        2.0 + 511.0 + 256.0);

    // A worker without a spin whose periods end after 32 to 63 us of sleep
    // (step 6): placed right (97 us with scale 2), a spin of 7 steps ends
    // them awake and costs less than a wake up each at spin_weight 0.25;
    // placed after the rounds of every step (349 us) they would look too
    // long for any spin to pay.
    {
        periods_type periods{};
        periods[6] = 100;
        double const asleep = tuner::settings_cost(
            periods, none, 0, 2.0f, 0, 2.0f, max_period, wake_cost, 0.25f);
        double const spinning = tuner::settings_cost(
            periods, none, 0, 2.0f, 7, 2.0f, max_period, wake_cost, 0.25f);
        HPX_TEST_LT(spinning, asleep);
    }

    // a period of 7 us: awake for all of it, through rounds and spin, or a
    // wake up
    HPX_TEST_EQ(tuner::timeline_cost(
                    7.0, 3, 0.125f, max_period, wake_cost, spin_weight),
        7.0);
    HPX_TEST_EQ(tuner::timeline_cost(
                    7.0, 0, 0.125f, max_period, wake_cost, spin_weight),
        0.125 + 50.0);
    // rounds alone may keep a worker awake as long
    HPX_TEST_EQ(
        tuner::timeline_cost(7.0, 0, 8.0f, max_period, wake_cost, spin_weight),
        7.0);
    // a period of 100 us after a spin of one step: the spin (1 us), the
    // rounds before steps 0 to 5 (1 + 2 + ... + 32 us) and a wake up for each
    // of the steps 1 to 5 slept in
    HPX_TEST_EQ(tuner::timeline_cost(
                    100.0, 1, 1.0f, max_period, wake_cost, spin_weight),
        1.0 + (1.0 + 2.0 + 4.0 + 8.0 + 16.0 + 32.0) + 5 * 50.0);
}

// invalid entries are reported when the tuner is created
void test_invalid_entries()
{
    auto const create = [](std::string wake_cost, std::string spin_weight) {
        policies::scheduler_tuner_context context;
        context.lookup = [wake_cost = std::move(wake_cost),
                             spin_weight = std::move(spin_weight)](
                             std::string_view key,
                             std::string_view default_value) {
            if (key == "adaptive-spin.wake_cost")
                return wake_cost;
            if (key == "adaptive-spin.spin_weight")
                return spin_weight;
            return std::string(default_value);
        };
        bool caught = false;
        try
        {
            [[maybe_unused]] auto t =
                policies::create_scheduler_tuner("adaptive-spin", context);
        }
        catch (hpx::exception const& e)
        {
            caught = true;
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
        }
        return caught;
    };

    HPX_TEST(!create("", "1"));
    HPX_TEST(!create("20", "0.5"));
    HPX_TEST(create("-1", "1"));
    HPX_TEST(create("fast", "1"));
    HPX_TEST(create("20", "-2"));
    HPX_TEST(create("20", "1x"));
}

// Without a runtime, counts added by hand: with a maximum age the tuner
// halves the counts of a worker only once it has seen min_periods new idle
// periods (and decides then), or once max_age has passed (without a
// decision); without one it halves them at every update.
void test_max_age()
{
    using policies::scheduler_step_counter;
    constexpr std::chrono::milliseconds update_period(20);
    // long idle periods (step 9, 511 to 1023 us): sleeping is cheaper than
    // any spin, so a decision stops spinning
    constexpr std::size_t long_step = 9;

    auto const run = [&](std::chrono::milliseconds const max_age,
                         std::uint32_t const per_update,
                         std::size_t const num_updates) {
        policies::scheduler_tuning_counters counters(1);
        policies::scheduler_tuning_parameters parameters(1);
        std::size_t const spin = parameters.add("hpx.min_idle_backoff_time",
            0.0f, 1000.0f, true, configured_spin_time_default);

        tuner t(update_period, 0.0f, 1.0f, max_age);
        t.attach(parameters);
        std::vector<float> spin_times;
        for (std::size_t u = 0; u != num_updates; ++u)
        {
            for (std::uint32_t i = 0; i != per_update; ++i)
            {
                counters.add_step(0, scheduler_step_counter::woken_up,
                    static_cast<std::uint32_t>(long_step));
            }
            t.update(counters, parameters);
            spin_times.push_back(parameters.get<float>(0, spin));
        }
        return spin_times;
    };

    // 6 periods per update, halved at every update: the counts stay at
    // about 11, below min_periods, and the spin time stays
    {
        auto const spin_times = run(std::chrono::milliseconds(0), 6, 10);
        for (float const s : spin_times)
            HPX_TEST_EQ(s, configured_spin_time_default);
    }

    // the same with a maximum age: 18 new periods after 3 updates, the
    // tuner decides then and stops spinning
    {
        auto const spin_times = run(std::chrono::milliseconds(1000), 6, 4);
        HPX_TEST_EQ(spin_times[0], configured_spin_time_default);
        HPX_TEST_EQ(spin_times[1], configured_spin_time_default);
        HPX_TEST_EQ(spin_times[2], tuner::spin_time_of_steps(0));
        HPX_TEST_EQ(spin_times[3], tuner::spin_time_of_steps(0));
    }

    // 1 period per update and a maximum age of 5 updates: the new periods
    // never reach min_periods before they are halved, so no decision
    {
        auto const spin_times = run(std::chrono::milliseconds(100), 1, 40);
        for (float const s : spin_times)
            HPX_TEST_EQ(s, configured_spin_time_default);
    }
}

// The step a period ended in means a different idle time under other
// settings, so the periods collected before a decision that changed the
// settings are dropped: after long periods made the worker stop spinning,
// 20 short ones decide alone (and make it spin), instead of being weighed
// against the halved long ones, which would make spinning not pay.
void test_drop_after_change()
{
    using policies::scheduler_step_counter;
    constexpr std::chrono::milliseconds update_period(20);

    policies::scheduler_tuning_counters counters(1);
    policies::scheduler_tuning_parameters parameters(1);
    std::size_t const spin = parameters.add("hpx.min_idle_backoff_time", 0.0f,
        1000.0f, true, configured_spin_time_default);

    tuner t(update_period, 0.0f, 1.0f, std::chrono::milliseconds(0));
    t.attach(parameters);

    auto const add = [&](std::size_t const step, std::uint32_t const count) {
        for (std::uint32_t i = 0; i != count; ++i)
        {
            counters.add_step(0, scheduler_step_counter::woken_up,
                static_cast<std::uint32_t>(step));
        }
    };

    // long periods (step 9): stop spinning
    add(9, 40);
    t.update(counters, parameters);
    HPX_TEST_EQ(parameters.get<float>(0, spin), tuner::spin_time_of_steps(0));

    // short periods (step 2, 2 to 3 us): spinning pays for them alone
    add(2, 20);
    t.update(counters, parameters);
    HPX_TEST_LT(tuner::spin_time_of_steps(0), parameters.get<float>(0, spin));
}

// A worker sleeps once a step's period reaches its spin time, and the
// periods grow up to hpx.max_idle_backoff_time only: the tuner never sets a
// spin time longer than that, which would never end. Periods in step 9 (511
// to 1023 us) with a wake up far dearer than spinning: a spin through all 10
// steps (1024 us) where the longest step allows it. Where it is 1000 us, the
// longest spin left (9 steps, 511 us) still ends in a wake up for each of
// them, so no spin is cheapest; before the limit the tuner chose 1024 us
// there too, a spin that never ends.
void test_longest_spin()
{
    using policies::scheduler_step_counter;

    auto const spin_for = [](float const max_period) {
        policies::scheduler_tuning_counters counters(1);
        policies::scheduler_tuning_parameters parameters(1);
        std::size_t const spin = parameters.add("hpx.min_idle_backoff_time",
            0.0f, 100000.0f, true, configured_spin_time_default);
        parameters.add(
            "hpx.max_idle_backoff_time", 1.0f, 100000.0f, true, max_period);

        tuner t(std::chrono::milliseconds(20), 100000.0f, 1.0f,
            std::chrono::milliseconds(0));
        t.attach(parameters);
        for (int i = 0; i != 64; ++i)
        {
            counters.add_step(0, scheduler_step_counter::woken_up, 9);
        }
        t.update(counters, parameters);
        return parameters.get<float>(0, spin);
    };

    HPX_TEST_EQ(spin_for(2000.0f), tuner::spin_time_of_steps(10));
    float const capped = spin_for(1000.0f);
    HPX_TEST_LTE(capped, 1000.0f);
    HPX_TEST_EQ(capped, tuner::spin_time_of_steps(0));
}

// Without hpx.scheduler_tuner.adaptive-spin.tune_rounds_scale the tuner leaves
// the rounds scale as configured; with it, a worker without a scale starts at
// 1. The entry takes 0 or 1 only.
void test_tune_rounds_scale()
{
    auto const scale_after_attach = [](std::string const& tune,
                                        float const configured) {
        policies::scheduler_tuner_context context;
        context.lookup = [tune](std::string_view key,
                             std::string_view default_value) {
            if (key == "adaptive-spin.tune_rounds_scale")
                return tune;
            return std::string(default_value);
        };
        auto t = policies::create_scheduler_tuner("adaptive-spin", context);

        policies::scheduler_tuning_parameters parameters(2);
        parameters.add("hpx.min_idle_backoff_time", 0.0f, 100000.0f, true,
            configured_spin_time_default);
        std::size_t const scale = parameters.add(
            "hpx.idle_backoff_rounds_scale", 0.0f, 64.0f, true, configured);
        t->attach(parameters);
        return parameters.get<float>(1, scale);
    };

    HPX_TEST_EQ(scale_after_attach("0", 0.0f), 0.0f);
    HPX_TEST_EQ(scale_after_attach("0", 4.0f), 4.0f);
    HPX_TEST_EQ(scale_after_attach("1", 0.0f), 1.0f);
    HPX_TEST_EQ(scale_after_attach("1", 4.0f), 4.0f);

    for (char const* const invalid : {"2", "yes", "-1", ""})
    {
        bool caught = false;
        try
        {
            [[maybe_unused]] auto const s = scale_after_attach(invalid, 0.0f);
        }
        catch (hpx::exception const& e)
        {
            caught = true;
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
        }
        HPX_TEST(caught);
    }
}

// With hpx.scheduler_tuner.adaptive-spin.tune_sentinel the tuner weighs the
// time the sentinel spun (sentinel_spun, spin_weight per us of the step's
// period) against the wake ups its finds saved (sentinel_found_work,
// wake_cost each, here the configured spin time of 50 us): it turns the
// sentinel off after sentinel_drop_after updates in a row in which it didn't
// pay, and on again for one update every sentinel_probe_every updates.
// Without the entry it leaves the setting alone. Counts added by hand,
// without a runtime, on two workers.
void test_tune_sentinel()
{
    using policies::scheduler_step_counter;
    // static, so that the local class below may use it
    static constexpr std::chrono::milliseconds update_period(20);

    struct pool
    {
        explicit pool(bool const tune_sentinel, float const max_time = 1000.0f,
            float const wake_cost = 0.0f)
          : t(update_period, wake_cost, 1.0f, std::chrono::milliseconds(0),
                false, tune_sentinel)
        {
            parameters.add("hpx.min_idle_backoff_time", 0.0f, 100000.0f, true,
                configured_spin_time_default);
            parameters.add(
                "hpx.max_idle_backoff_time", 1.0f, 100000.0f, true, max_time);
            sentinel = parameters.add("hpx.scheduler_policy.idle_sentinel",
                std::uint32_t(0), std::uint32_t(1), false, std::uint32_t(1));
            t.attach(parameters);
        }

        // the sentinel spun through the given step spun times on each
        // worker, and found work found times of them; then an update
        void update(std::uint32_t const step, std::uint32_t const spun,
            std::uint32_t const found)
        {
            for (std::size_t w = 0; w != 2; ++w)
            {
                for (std::uint32_t i = 0; i != spun; ++i)
                {
                    counters.add_step(
                        w, scheduler_step_counter::sentinel_spun, step);
                }
                for (std::uint32_t i = 0; i != found; ++i)
                {
                    counters.add_step(
                        w, scheduler_step_counter::sentinel_found_work, step);
                }
            }
            t.update(counters, parameters);
        }

        [[nodiscard]] std::uint32_t value() const
        {
            return parameters.get<std::uint32_t>(sentinel);
        }

        policies::scheduler_tuning_counters counters{2};
        policies::scheduler_tuning_parameters parameters{2};
        std::size_t sentinel = policies::scheduler_tuning_parameters::npos;
        tuner t;
    };

    // the sentinel spins through the 512 us step and never finds work: each
    // update costs 512 us per spin and saves nothing
    constexpr std::uint32_t long_step = 9;

    // (a) without tune_sentinel the setting never changes, and the tuner
    // doesn't name it
    {
        pool p(false);
        HPX_TEST_EQ(p.t.settings().size(), std::size_t(1));
        for (std::uint32_t u = 0; u != 4 * tuner::sentinel_probe_every; ++u)
        {
            p.update(long_step, 10, 0);
            HPX_TEST_EQ(p.value(), 1u);
        }
    }

    // (b) a sentinel that spins a lot and finds nothing is turned off after
    // sentinel_drop_after updates
    pool p(true);
    HPX_TEST_EQ(p.t.settings().size(), std::size_t(2));
    HPX_TEST_EQ(p.t.settings().back(),
        std::string_view("hpx.scheduler_policy.idle_sentinel"));
    for (std::uint32_t u = 1; u != tuner::sentinel_drop_after; ++u)
    {
        p.update(long_step, 10, 0);
        HPX_TEST_EQ(p.value(), 1u);
    }
    p.update(long_step, 10, 0);
    HPX_TEST_EQ(p.value(), 0u);

    // (c) while off, no sentinel spins; the probe turns it on at the
    // sentinel_probe_every-th update after the drop
    for (std::uint32_t u = 1; u != tuner::sentinel_probe_every; ++u)
    {
        p.update(long_step, 0, 0);
        HPX_TEST_EQ(p.value(), 0u);
    }
    p.update(long_step, 0, 0);
    HPX_TEST_EQ(p.value(), 1u);

    // a probe that doesn't pay turns it off again at once
    p.update(long_step, 10, 0);
    HPX_TEST_EQ(p.value(), 0u);

    // the next probe, in which the sentinel finds work in the 4 us step
    // every time (4 us spun against a wake up of 50 us), keeps it on
    for (std::uint32_t u = 1; u != tuner::sentinel_probe_every; ++u)
    {
        p.update(long_step, 0, 0);
        HPX_TEST_EQ(p.value(), 0u);
    }
    p.update(long_step, 0, 0);
    HPX_TEST_EQ(p.value(), 1u);
    for (std::uint32_t u = 0; u != 2 * tuner::sentinel_probe_every; ++u)
    {
        p.update(2, 10, 10);
        HPX_TEST_EQ(p.value(), 1u);
    }

    // (d) a sentinel that finds work in most of its spins through the 32 us
    // step (8 wake ups of 50 us saved against 10 spins of 32 us) stays on,
    // also when an update in which it doesn't pay comes in between
    {
        pool q(true);
        for (std::uint32_t u = 0; u != 4 * tuner::sentinel_probe_every; ++u)
        {
            if (u % tuner::sentinel_drop_after == 0)
            {
                q.update(long_step, 10, 0);
            }
            else
            {
                q.update(5, 10, 8);
            }
            HPX_TEST_EQ(q.value(), 1u);
        }
    }

    // (e) the last step counts all later ones: a sentinel that finds work in
    // every spin through it, with wake ups of 2000 us, pays with periods of
    // at most 1000 us, but not with periods of 8000 us
    {
        constexpr std::uint32_t last_step =
            policies::scheduler_tuning_counters::steps - 1;
        pool short_periods(true, 1000.0f, 2000.0f);
        pool long_periods(true, 8000.0f, 2000.0f);
        for (std::uint32_t u = 0; u != tuner::sentinel_drop_after; ++u)
        {
            short_periods.update(last_step, 10, 10);
            long_periods.update(last_step, 10, 10);
        }
        HPX_TEST_EQ(short_periods.value(), 1u);
        HPX_TEST_EQ(long_periods.value(), 0u);
    }

    // a scheduler without the setting: the tuner leaves the pool alone
    {
        policies::scheduler_tuning_counters counters(1);
        policies::scheduler_tuning_parameters parameters(1);
        parameters.add("hpx.min_idle_backoff_time", 0.0f, 100000.0f, true,
            configured_spin_time_default);
        tuner t(update_period, 0.0f, 1.0f, std::chrono::milliseconds(0), false,
            true);
        t.attach(parameters);
        for (std::uint32_t u = 0; u != 2 * tuner::sentinel_drop_after; ++u)
        {
            counters.add_step(0, scheduler_step_counter::sentinel_spun, 9);
            t.update(counters, parameters);
        }
        HPX_TEST_EQ(parameters.find("hpx.scheduler_policy.idle_sentinel"),
            policies::scheduler_tuning_parameters::npos);
    }

    // the entry takes 0 or 1 only
    auto const create = [](std::string const& tune) {
        policies::scheduler_tuner_context context;
        context.lookup = [tune](std::string_view key,
                             std::string_view default_value) {
            if (key == "adaptive-spin.tune_sentinel")
                return tune;
            return std::string(default_value);
        };
        return policies::create_scheduler_tuner("adaptive-spin", context);
    };
    HPX_TEST_EQ(create("1")->find<tuner>()->settings().size(), std::size_t(2));
    HPX_TEST_EQ(create("0")->find<tuner>()->settings().size(), std::size_t(1));
    bool caught = false;
    try
    {
        [[maybe_unused]] auto const t = create("2");
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
    }
    HPX_TEST(caught);
}

// hpx.scheduler_tuner.record adds the part that records to the adaptive-spin
// tuner
void test_record()
{
    std::string const prefix = "adaptive_spin_tuner_record";
    std::string const file = prefix + ".csv";
    {
        policies::scheduler_tuner_context context;
        context.lookup = [&](std::string_view key,
                             std::string_view default_value) {
            if (key == "record")
                return prefix;
            return std::string(default_value);
        };
        auto const recorded =
            policies::create_scheduler_tuner("adaptive-spin", context);
        HPX_TEST_EQ(recorded->parts().size(), std::size_t(2));
        HPX_TEST(recorded->find<policies::record_tuner>() != nullptr);
        HPX_TEST(recorded->find<tuner>() != nullptr);
        HPX_TEST(std::filesystem::exists(file));
    }
    std::error_code ec;
    std::filesystem::remove(file, ec);

    auto const plain = policies::create_scheduler_tuner("adaptive-spin");
    HPX_TEST_EQ(plain->parts().size(), std::size_t(1));
    HPX_TEST(plain->find<policies::record_tuner>() == nullptr);
}

///////////////////////////////////////////////////////////////////////////////
// long enough for a worker to see min_periods idle periods between two
// updates (one per burst below), also where a sleep of 2 ms lasts a timer
// tick of about 15.6 ms (Windows)
constexpr std::chrono::milliseconds period(250);
constexpr std::chrono::seconds timeout(20);
constexpr float configured_spin_time = 50.0f;

// the smallest and largest spin time of the workers after an update, and the
// idle periods the scheduler counted
std::atomic<std::size_t> updates{0};
std::atomic<float> smallest_spin_time{(std::numeric_limits<float>::max)()};
std::atomic<float> largest_spin_time{0.0f};
std::atomic<std::uint64_t> counted_periods{0};

// an adaptive-spin tuner that reports what it set
struct watching_tuner final : tuner
{
    watching_tuner()
      : tuner(::period)
    {
    }

    void attach(policies::scheduler_tuning_parameters& parameters) override
    {
        tuner::attach(parameters);
        spin_time = parameters.find("hpx.min_idle_backoff_time");
    }

    void update(policies::scheduler_tuning_counters const& counters,
        policies::scheduler_tuning_parameters& parameters) override
    {
        tuner::update(counters, parameters);

        float smallest = (std::numeric_limits<float>::max)();
        float largest = 0.0f;
        std::uint64_t periods = 0;
        for (std::size_t w = 0; w != parameters.num_workers(); ++w)
        {
            float const value = parameters.get<float>(w, spin_time);
            smallest = (std::min) (smallest, value);
            largest = (std::max) (largest, value);
            for (std::size_t step = 0;
                step != policies::scheduler_tuning_counters::steps; ++step)
            {
                periods += counters.get_step(
                    w, policies::scheduler_step_counter::spin_found_work, step);
                periods += counters.get_step(
                    w, policies::scheduler_step_counter::woken_up, step);
                periods += counters.get_step(w,
                    policies::scheduler_step_counter::sentinel_found_work,
                    step);
            }
        }
        smallest_spin_time = smallest;
        largest_spin_time = largest;
        counted_periods = periods;
        ++updates;
    }

    std::size_t spin_time = policies::scheduler_tuning_parameters::npos;
};

// bursts of small tasks with long idle periods in between: the tuner sees
// mostly long periods and stops spinning, or spins for one step only (the
// idle periods within a burst are short, and they may be enough to make one
// step the cheapest)
int test_long_idle_periods()
{
    auto const deadline = std::chrono::steady_clock::now() + timeout;
    while (smallest_spin_time.load() > tuner::spin_time_of_steps(1) &&
        std::chrono::steady_clock::now() < deadline)
    {
        std::vector<hpx::future<void>> burst;
        for (int i = 0; i != 8; ++i)
        {
            burst.push_back(hpx::async([] {}));
        }
        hpx::wait_all(burst);

        // about two milliseconds: longer than all steps a spin can have
        hpx::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return hpx::local::finalize();
}

void test_tuner_in_scheduler()
{
    policies::register_scheduler_tuner_part(
        "watching", [](policies::scheduler_tuner_context const&) {
            return std::make_unique<watching_tuner>();
        });

    hpx::local::init_params init_args;
    // A worker calls the idle backoff after hpx.max_idle_loop_count empty
    // rounds of its scheduling loop; with few rounds the backoff steps make
    // up most of an idle period, so that long periods take many steps.
    init_args.cfg = {"hpx.os_threads=2", "hpx.scheduler_tuner=watching",
        "hpx.max_idle_loop_count=10",
        "hpx.min_idle_backoff_time=" +
            std::to_string(static_cast<int>(configured_spin_time))};
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default",
            hpx::resource::scheduling_policy::local_priority_tuned_fifo);
    };
    HPX_TEST_EQ(
        hpx::local::init(test_long_idle_periods, argc_, argv_, init_args), 0);

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    HPX_TEST_LT(std::size_t(0), updates.load());
    HPX_TEST_LT(std::uint64_t(0), counted_periods.load());

    // a worker stopped spinning (one step of 1 us is slept through), or
    // spins for one step only
    HPX_TEST_LTE(smallest_spin_time.load(), tuner::spin_time_of_steps(1));

    // the spin times are within the tuner's range: the worker that runs the
    // bursts sees short periods and may spin longer than configured
    HPX_TEST_LTE(largest_spin_time.load(),
        tuner::spin_time_of_steps(tuner::max_spin_steps));
#endif
}

int main(int argc, char* argv[])
{
    argc_ = argc;
    argv_ = argv;

    test_spin_steps();
    test_step_events();
    test_cheapest_spin();
    test_timeline();
    test_invalid_entries();
    test_max_age();
    test_drop_after_change();
    test_longest_spin();
    test_tune_rounds_scale();
    test_tune_sentinel();
    test_record();
    test_tuner_in_scheduler();

    return hpx::util::report_errors();
}
