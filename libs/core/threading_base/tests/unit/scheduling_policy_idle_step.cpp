//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The idle steps of the tuned scheduling rules (rules 6 and 7) follow the
// current values of the per-worker settings, also for a period an idle worker
// sleeps through (or spins through as the sentinel). Without a spin a worker
// sleeps for the maximum period at once.
//
// Rule 2 for new threads: a thread queued for another worker wakes up only
// that one if it sleeps, unless it is larger than
// hpx.scheduler_policy.wake_target_only_max_size; then a target that is awake
// makes the scheduler wake up one other sleeping worker (target_or_one).

#include <hpx/config.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
using hpx::threads::policies::idle_step;
using hpx::threads::policies::scheduling_policy;
using hpx::threads::policies::scheduling_policy_init_parameters;
using hpx::threads::policies::thread_queue_init_parameters;
using hpx::threads::policies::tuned_scheduling_rules;
using hpx::threads::policies::wake_action;

namespace {

    // rounds of calibration_pauses_per_round pauses per microsecond, as
    // measured at startup
    constexpr double rate = 4.0;

    std::uint64_t rounds(double const us, double const rounds_per_us)
    {
        return static_cast<std::uint64_t>(std::llround(us * rounds_per_us));
    }

    struct rules_for_test
    {
        rules_for_test()
          : rules(2)
        {
            rules.register_parameters(thread_queue_init_parameters(),
                scheduling_policy_init_parameters());

            auto const& parameters = rules.parameters();
            min_time = parameters.find("hpx.min_idle_backoff_time");
            max_time = parameters.find("hpx.max_idle_backoff_time");
            interval = parameters.find("hpx.idle_backoff_steal_check_interval");
            HPX_TEST(min_time != parameters.npos);
            HPX_TEST(max_time != parameters.npos);
            HPX_TEST(interval != parameters.npos);
        }

        tuned_scheduling_rules rules;
        std::size_t min_time;
        std::size_t max_time;
        std::size_t interval;
    };

    // the period after this many periods without work (2^30 us) is capped at
    // hpx.max_idle_backoff_time, which is not shorter than
    // hpx.min_idle_backoff_time: it is slept through
    constexpr std::uint32_t sleep_count = 30;

    void test_spin_step()
    {
        rules_for_test t;
        auto& parameters = t.rules.parameters();

        // the first period (1 us) is spun through
        idle_step const step = t.rules.idle_step_for(0, 0, rate);
        HPX_TEST_EQ(step.period.count(), 1);
        HPX_TEST_EQ(step.pauses_per_round,
            scheduling_policy::calibration_pauses_per_round);
        HPX_TEST_EQ(step.spin_rounds, rounds(1.0, rate));
        HPX_TEST_EQ(step.steal_check_rounds,
            rounds(static_cast<double>(parameters.get<float>(0, t.interval)),
                rate));
    }

    void test_sleep_step()
    {
        rules_for_test t;
        auto& parameters = t.rules.parameters();

        idle_step const step = t.rules.idle_step_for(0, sleep_count, rate);
        HPX_TEST_EQ(step.spin_rounds, std::uint64_t(0));
        HPX_TEST_EQ(static_cast<float>(step.period.count()),
            parameters.get<float>(0, t.max_time));

        // the rounds and the interval to look at the queues to steal from in
        // rounds are given also for a period to sleep, for a worker that
        // becomes the sentinel and spins through it instead
        HPX_TEST_EQ(step.pauses_per_round,
            scheduling_policy::calibration_pauses_per_round);
        HPX_TEST_EQ(step.steal_check_rounds,
            rounds(static_cast<double>(parameters.get<float>(0, t.interval)),
                rate));
    }

    void test_tuned_pauses()
    {
        rules_for_test t;
        auto& parameters = t.rules.parameters();
        std::size_t const pauses =
            parameters.find("hpx.idle_backoff_spin_round_pauses");
        HPX_TEST(pauses != parameters.npos);

        // a tuner gives worker 1 rounds of 4 times the pauses, which last 4
        // times as long
        parameters.set(
            1, pauses, 4 * scheduling_policy::calibration_pauses_per_round);
        double const rate1 = rate / 4.0;
        double const interval =
            static_cast<double>(parameters.get<float>(1, t.interval));

        idle_step const spin = t.rules.idle_step_for(1, 4, rate);
        HPX_TEST_EQ(spin.pauses_per_round,
            4 * scheduling_policy::calibration_pauses_per_round);
        HPX_TEST_EQ(spin.spin_rounds, rounds(16.0, rate1));
        HPX_TEST_EQ(spin.steal_check_rounds, rounds(interval, rate1));

        // the sentinel spins rounds of the same pauses
        idle_step const sleep = t.rules.idle_step_for(1, sleep_count, rate);
        HPX_TEST_EQ(sleep.spin_rounds, std::uint64_t(0));
        HPX_TEST_EQ(sleep.pauses_per_round,
            4 * scheduling_policy::calibration_pauses_per_round);
        HPX_TEST_EQ(sleep.steal_check_rounds, rounds(interval, rate1));

        // worker 0 keeps the default
        HPX_TEST_EQ(
            t.rules.idle_step_for(0, sleep_count, rate).pauses_per_round,
            scheduling_policy::calibration_pauses_per_round);
    }

    void test_tuned_interval()
    {
        rules_for_test t;
        auto& parameters = t.rules.parameters();

        // a tuner changes the interval of worker 1 only
        parameters.set(1, t.interval, 20.0f);

        idle_step const step0 = t.rules.idle_step_for(0, sleep_count, rate);
        idle_step const step1 = t.rules.idle_step_for(1, sleep_count, rate);
        HPX_TEST_EQ(step0.steal_check_rounds,
            rounds(static_cast<double>(parameters.get<float>(0, t.interval)),
                rate));
        HPX_TEST_EQ(step1.steal_check_rounds, rounds(20.0, rate));

        idle_step const spin1 = t.rules.idle_step_for(1, 0, rate);
        HPX_TEST_EQ(spin1.steal_check_rounds, rounds(20.0, rate));
    }

    // rule 7 without a spin: a minimum of 1 us or less spins nothing, and
    // the worker sleeps for the maximum period from the first one on
    // instead of through the short periods
    void test_no_spin_sleeps_at_once()
    {
        rules_for_test t;
        auto& parameters = t.rules.parameters();
        float const max_time = parameters.get<float>(0, t.max_time);

        HPX_TEST(!t.rules.sleeps_at_once(0));
        parameters.set(1, t.min_time, 1.0f);
        HPX_TEST(t.rules.sleeps_at_once(1));
        HPX_TEST(!t.rules.sleeps_at_once(0));

        for (std::uint32_t const count : {0u, 1u, 5u, sleep_count})
        {
            idle_step const step = t.rules.idle_step_for(1, count, rate);
            HPX_TEST_EQ(step.spin_rounds, std::uint64_t(0));
            HPX_TEST_EQ(static_cast<float>(step.period.count()), max_time);
        }

        // also with a minimum of 0
        parameters.set(1, t.min_time, 0.0f);
        HPX_TEST(t.rules.sleeps_at_once(1));
        HPX_TEST_EQ(static_cast<float>(
                        t.rules.idle_step_for(1, 0, rate).period.count()),
            max_time);

        // a minimum of 2 us spins the first period as before
        parameters.set(1, t.min_time, 2.0f);
        HPX_TEST(!t.rules.sleeps_at_once(1));
        idle_step const spin = t.rules.idle_step_for(1, 0, rate);
        HPX_TEST_EQ(spin.period.count(), 1);
        HPX_TEST_EQ(spin.spin_rounds, rounds(1.0, rate));
        HPX_TEST_EQ(t.rules.idle_step_for(1, 1, rate).period.count(), 2);
        HPX_TEST_EQ(
            t.rules.idle_step_for(1, 1, rate).spin_rounds, std::uint64_t(0));
    }

    // the step in which an idle period of a given length would have ended
    // with the doubling periods (1, 2, 4 ... us, at most the maximum): step i
    // ends after 2^(i+1) - 1 us
    void test_step_of_idle_time()
    {
        constexpr double max_time = 1000.0;
        auto const step = [](double const us, double const longest) {
            return scheduling_policy::step_of_idle_time(us, longest);
        };
        HPX_TEST_EQ(step(0.0, max_time), 0u);
        HPX_TEST_EQ(step(1.0, max_time), 0u);
        HPX_TEST_EQ(step(1.5, max_time), 1u);
        HPX_TEST_EQ(step(3.0, max_time), 1u);
        HPX_TEST_EQ(step(3.5, max_time), 2u);
        HPX_TEST_EQ(step(63.0, max_time), 5u);
        HPX_TEST_EQ(step(64.0, max_time), 6u);
        HPX_TEST_EQ(step(1023.0, max_time), 9u);
        // the step of 1024 us is capped at 1000 us, the last step counts all
        // longer periods
        HPX_TEST_EQ(step(1500.0, max_time), 10u);
        HPX_TEST_EQ(step(1.0e6, max_time), 10u);
        // with a shorter maximum the steps after it last the maximum each
        HPX_TEST_EQ(step(7.0, 2.0), 3u);
        HPX_TEST_EQ(step(7.5, 2.0), 4u);
    }

    // the time the steps before a given one take: a period that ends right
    // after it has ended in that step
    void test_idle_time_before_step()
    {
        for (double const longest : {1000.0, 2.0})
        {
            HPX_TEST_EQ(
                scheduling_policy::idle_time_before_step(0, longest), 0.0);
            for (std::uint32_t i = 0;
                i != hpx::threads::policies::scheduler_tuning_counters::steps;
                ++i)
            {
                double const before =
                    scheduling_policy::idle_time_before_step(i, longest);
                HPX_TEST_EQ(
                    scheduling_policy::step_of_idle_time(before + 0.5, longest),
                    i);
            }
        }
        HPX_TEST_EQ(scheduling_policy::idle_time_before_step(6, 1000.0), 63.0);

        // all steps past the last one count as the last one
        HPX_TEST_EQ(
            scheduling_policy::idle_time_before_step(1000, 1000.0), 1023.0);
    }

    void test_at_least_one_round()
    {
        rules_for_test t;
        auto& parameters = t.rules.parameters();

        // an interval shorter than a round still looks every round
        parameters.set_all(t.interval, 0.0f);

        HPX_TEST_EQ(t.rules.idle_step_for(0, 0, rate).steal_check_rounds,
            std::uint64_t(1));
        HPX_TEST_EQ(
            t.rules.idle_step_for(0, sleep_count, rate).steal_check_rounds,
            std::uint64_t(1));
    }
    // rule 2 by size: decided by the rules alone, so that a test of the
    // scheduler doesn't have to catch the workers asleep
    void test_wake_target_by_size()
    {
        using hpx::threads::task_size;
        using hpx::threads::thread_priority;

        rules_for_test t;
        auto& parameters = t.rules.parameters();
        std::size_t const max_size =
            parameters.find("hpx.scheduler_policy.wake_target_only_max_size");
        std::size_t const target_only =
            parameters.find("hpx.scheduler_policy.wake_target_only");
        HPX_TEST(max_size != parameters.npos);
        HPX_TEST(target_only != parameters.npos);

        // queued by worker 0 for worker 1
        auto const decide = [&](task_size const size,
                                thread_priority const priority =
                                    thread_priority::normal) {
            return t.rules.wake_for_small(thread_queue_init_parameters(), 1, 0,
                priority, size, true, [] { return false; });
        };

        // the defaults: up to small only the target, larger ones another
        // worker if the target is awake
        for (task_size const size :
            {task_size::unknown, task_size::nano, task_size::small_})
        {
            HPX_TEST(decide(size) == wake_action::target_if_sleeping);
        }
        for (task_size const size : {task_size::medium, task_size::large})
        {
            HPX_TEST(decide(size) == wake_action::target_or_one);
        }

        // a priority other than normal wakes up workers as before
        HPX_TEST(decide(task_size::large, thread_priority::high) ==
            wake_action::all);

        // large: rule 2 for all sizes, as before
        parameters.set_all(
            max_size, static_cast<std::uint32_t>(task_size::large));
        HPX_TEST(decide(task_size::large) == wake_action::target_if_sleeping);

        // medium: only large threads wake up another worker
        parameters.set_all(
            max_size, static_cast<std::uint32_t>(task_size::medium));
        HPX_TEST(decide(task_size::medium) == wake_action::target_if_sleeping);
        HPX_TEST(decide(task_size::large) == wake_action::target_or_one);

        // without rule 2 every thread wakes up workers as before
        parameters.set_all(target_only, 0u);
        HPX_TEST(decide(task_size::small_) == wake_action::all);
        HPX_TEST(decide(task_size::large) == wake_action::all);

        // a thread queued for the calling worker isn't decided by rule 2
        parameters.set_all(target_only, 1u);
        HPX_TEST(t.rules.wake_for_small(thread_queue_init_parameters(), 0, 0,
                     thread_priority::normal, task_size::large, true,
                     [] { return true; }) == wake_action::none);
    }
}    // namespace
#endif

int main()
{
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    test_spin_step();
    test_sleep_step();
    test_tuned_interval();
    test_tuned_pauses();
    test_at_least_one_round();
    test_no_spin_sleeps_at_once();
    test_step_of_idle_time();
    test_idle_time_before_step();
    test_wake_target_by_size();
#endif

    return hpx::util::report_errors();
}
