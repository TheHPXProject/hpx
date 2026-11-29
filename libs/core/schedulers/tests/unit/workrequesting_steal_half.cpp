//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The steal-half rule of the work-requesting scheduler: the decision itself
// (next_steal_half), its built-in numbers (fixed_workrequesting_rules), and
// the tunable settings of the local-workrequesting-tuned-fifo scheduler
// (tuned_workrequesting_rules).

#include <hpx/config.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <type_traits>

namespace policies = hpx::threads::policies;

using policies::next_steal_half;
using policies::steal_half_settings;

constexpr steal_half_settings defaults{25, 2.0f, 1.0f};

// the decision, evaluated at compile time
static_assert(next_steal_half(false, 2.0, defaults));
static_assert(next_steal_half(true, 3.0, defaults));
static_assert(!next_steal_half(true, 1.5, defaults));
static_assert(!next_steal_half(true, 0.5, defaults));
static_assert(next_steal_half(false, 1.0, defaults));
static_assert(next_steal_half(false, 0.0, defaults));
static_assert(!next_steal_half(false, 1.5, defaults));

// the built-in numbers are those the configuration starts with, and don't
// take any space in the scheduler
static_assert(
    policies::fixed_workrequesting_rules::steal_half_for(0).interval == 25);
static_assert(
    policies::fixed_workrequesting_rules::steal_half_for(7).enable_ratio ==
    2.0f);
static_assert(
    policies::fixed_workrequesting_rules::steal_half_for(7).disable_ratio ==
    1.0f);
static_assert(
    policies::scheduling_policy_init_parameters{}.steal_adaptive_interval_ ==
    policies::fixed_workrequesting_rules::steal_half_for(0).interval);
static_assert(
    policies::scheduling_policy_init_parameters{}.steal_half_enable_ratio_ ==
    policies::fixed_workrequesting_rules::steal_half_for(0).enable_ratio);
static_assert(
    policies::scheduling_policy_init_parameters{}.steal_half_disable_ratio_ ==
    policies::fixed_workrequesting_rules::steal_half_for(0).disable_ratio);
static_assert(std::is_empty_v<policies::fixed_workrequesting_rules>);
static_assert(
    std::is_base_of_v<policies::fixed_workrequesting_rules::idle_rules,
        policies::fixed_workrequesting_rules>);

void test_next_steal_half()
{
    // enable: at least enable_ratio tasks per successful steal steals half,
    // whatever the worker did before
    HPX_TEST(next_steal_half(false, 2.0, defaults));
    HPX_TEST(next_steal_half(true, 2.0, defaults));
    HPX_TEST(next_steal_half(false, 10.0, defaults));

    // disable: below enable_ratio, a worker that stole half steals single
    // tasks, even at or below disable_ratio
    HPX_TEST(!next_steal_half(true, 1.999, defaults));
    HPX_TEST(!next_steal_half(true, 1.0, defaults));
    HPX_TEST(!next_steal_half(true, 0.0, defaults));

    // a worker that stole single tasks steals half again at or below
    // disable_ratio
    HPX_TEST(next_steal_half(false, 1.0, defaults));
    HPX_TEST(next_steal_half(false, 0.25, defaults));

    // hysteresis band: between the ratios it keeps stealing single tasks
    HPX_TEST(!next_steal_half(false, 1.001, defaults));
    HPX_TEST(!next_steal_half(false, 1.5, defaults));
    HPX_TEST(!next_steal_half(false, 1.999, defaults));

    // enable_ratio < disable_ratio: enable_ratio wins
    constexpr steal_half_settings inverted{25, 1.0f, 3.0f};
    HPX_TEST(next_steal_half(false, 2.0, inverted));
    HPX_TEST(next_steal_half(true, 2.0, inverted));
    HPX_TEST(next_steal_half(true, 1.0, inverted));
    HPX_TEST(!next_steal_half(true, 0.5, inverted));
    HPX_TEST(next_steal_half(false, 0.5, inverted));
}

// The decision from the counters of a sample: the ratio is taken over the
// steals counted, which exceed the interval if a tuner reduced it while the
// sample was counted.
static_assert(next_steal_half(true, 30u, 20u, defaults) ==
    next_steal_half(true, 1.5, defaults));
static_assert(next_steal_half(false, 7u, 0u, defaults) == false);
static_assert(next_steal_half(true, 7u, 0u, defaults) == true);

void test_next_steal_half_from_counts()
{
    // With the fixed rules the decision is made when exactly interval steals
    // were counted, so dividing by the steals equals dividing by the interval.
    for (std::uint32_t tasks : {0u, 10u, 25u, 40u, 50u, 100u})
    {
        for (bool current : {false, true})
        {
            HPX_TEST_EQ(next_steal_half(current, tasks, 25u, defaults),
                next_steal_half(
                    current, static_cast<double>(tasks) / 25.0, defaults));
        }
    }

    // A live reduction of the interval: a tuner lowered it from 25 to 5 after
    // the worker had counted 20 steals (num_recent_steals_ > interval).
    policies::thread_queue_init_parameters const init{};
    policies::tuned_workrequesting_rules rules(1);
    rules.register_parameters(
        init, policies::scheduling_policy_init_parameters{});
    std::size_t const interval =
        rules.parameters().find("hpx.scheduler_policy.steal_adaptive_interval");
    HPX_TEST_NEQ(interval, policies::scheduler_tuning_parameters::npos);
    rules.parameters().set(0, interval, 5u);

    steal_half_settings const reduced = rules.steal_half_for(0);
    HPX_TEST_EQ(reduced.interval, 5u);
    std::uint32_t const steals = 20;
    HPX_TEST_LT(reduced.interval, steals);

    // 30 tasks in 20 steals is 1.5 per steal, below enable_ratio: a worker
    // that stole half steals single tasks now. Dividing by the reduced
    // interval instead (30 / 5 = 6) would keep it stealing half.
    HPX_TEST(!next_steal_half(true, 30u, steals, reduced));
    HPX_TEST(next_steal_half(true, 30.0 / reduced.interval, reduced));

    // 25 tasks in 20 steals is 1.25 per steal, between the ratios: a worker
    // that stole single tasks keeps doing so (25 / 5 = 5 would switch it).
    HPX_TEST(!next_steal_half(false, 25u, steals, reduced));
    HPX_TEST(next_steal_half(false, 25.0 / reduced.interval, reduced));

    // 20 tasks in 20 steals is 1 per steal, at disable_ratio: back to half.
    HPX_TEST(next_steal_half(false, 20u, steals, reduced));
}

// the settings of tuned_workrequesting_rules: the five of the rules for idle
// workers, the four of the rules for new threads and the three of the
// steal-half rule
void test_tuned_registration()
{
    using params_type = policies::scheduler_tuning_parameters;
    using policies::tuning_parameter_type;

    policies::thread_queue_init_parameters const init{};
    policies::scheduling_policy_init_parameters policy_init;
    policy_init.steal_adaptive_interval_ = 40;
    policy_init.steal_half_enable_ratio_ = 3.5f;
    policy_init.steal_half_disable_ratio_ = 0.5f;

    policies::tuned_workrequesting_rules rules(2);
    static_assert(
        std::is_base_of_v<policies::tuned_workrequesting_rules::idle_rules,
            policies::tuned_workrequesting_rules>);
    rules.register_parameters(init, policy_init);

    params_type& parameters = rules.parameters();
    HPX_TEST_EQ(parameters.size(), std::size_t(15));

    std::set<std::string> names;
    for (std::size_t i = 0; i != parameters.size(); ++i)
    {
        names.insert(parameters.info(i).name);
    }
    std::set<std::string> const expected = {"hpx.max_idle_backoff_time",
        "hpx.min_idle_backoff_time", "hpx.idle_backoff_steal_check_interval",
        "hpx.idle_backoff_spin_round_pauses", "hpx.idle_backoff_rounds_scale",
        "hpx.fast_idle_cap_time", "hpx.scheduler_policy.free_pass_after_wake",
        "hpx.scheduler_policy.wake_one_max_size",
        "hpx.scheduler_policy.wake_target_only",
        "hpx.scheduler_policy.wake_target_only_max_size",
        "hpx.scheduler_policy.wake_if_nobody_spins",
        "hpx.scheduler_policy.wake_one_unless_placed_by_caller",
        "hpx.scheduler_policy.steal_adaptive_interval",
        "hpx.scheduler_policy.steal_half_enable_ratio",
        "hpx.scheduler_policy.steal_half_disable_ratio"};
    HPX_TEST(names == expected);

    // the rules for new threads are registered as well
    HPX_TEST_NEQ(parameters.find("hpx.scheduler_policy.wake_one_max_size"),
        params_type::npos);
    HPX_TEST_NEQ(parameters.find("hpx.scheduler_policy.wake_target_only"),
        params_type::npos);
    HPX_TEST_NEQ(parameters.find("hpx.scheduler_policy.wake_if_nobody_spins"),
        params_type::npos);
    HPX_TEST_NEQ(parameters.find(
                     "hpx.scheduler_policy.wake_one_unless_placed_by_caller"),
        params_type::npos);

    std::size_t const interval =
        parameters.find("hpx.scheduler_policy.steal_adaptive_interval");
    std::size_t const enable =
        parameters.find("hpx.scheduler_policy.steal_half_enable_ratio");
    std::size_t const disable =
        parameters.find("hpx.scheduler_policy.steal_half_disable_ratio");
    HPX_TEST_NEQ(interval, params_type::npos);
    HPX_TEST_NEQ(enable, params_type::npos);
    HPX_TEST_NEQ(disable, params_type::npos);

    // types, ranges and per-worker
    HPX_TEST(parameters.info(interval).type == tuning_parameter_type::integer);
    HPX_TEST(parameters.info(enable).type == tuning_parameter_type::real);
    HPX_TEST(parameters.info(disable).type == tuning_parameter_type::real);
    HPX_TEST(parameters.info(interval).per_worker);
    HPX_TEST(parameters.info(enable).per_worker);
    HPX_TEST(parameters.info(disable).per_worker);
    HPX_TEST_EQ(parameters.info(interval).min_value.as<std::uint32_t>(), 1u);
    HPX_TEST_EQ(
        parameters.info(interval).max_value.as<std::uint32_t>(), 65535u);
    HPX_TEST_EQ(parameters.info(enable).min_value.as<float>(), 0.0f);
    HPX_TEST_EQ(parameters.info(enable).max_value.as<float>(), 100.0f);
    HPX_TEST_EQ(parameters.info(disable).min_value.as<float>(), 0.0f);
    HPX_TEST_EQ(parameters.info(disable).max_value.as<float>(), 100.0f);

    // the configured values, for all workers
    for (std::size_t w = 0; w != parameters.num_workers(); ++w)
    {
        steal_half_settings const sh = rules.steal_half_for(w);
        HPX_TEST_EQ(sh.interval, 40u);
        HPX_TEST_EQ(sh.enable_ratio, 3.5f);
        HPX_TEST_EQ(sh.disable_ratio, 0.5f);
    }

    // values are clamped to their ranges
    parameters.set(0, interval, 0u);
    HPX_TEST_EQ(rules.steal_half_for(0).interval, 1u);
    parameters.set(0, interval, 70000u);
    HPX_TEST_EQ(rules.steal_half_for(0).interval, 65535u);
    parameters.set(0, enable, -1.0f);
    HPX_TEST_EQ(rules.steal_half_for(0).enable_ratio, 0.0f);
    parameters.set(0, enable, 1000.0f);
    HPX_TEST_EQ(rules.steal_half_for(0).enable_ratio, 100.0f);
    parameters.set(0, disable, std::numeric_limits<float>::quiet_NaN());
    HPX_TEST_EQ(rules.steal_half_for(0).disable_ratio, 0.0f);

    // a change for one worker doesn't change the others
    parameters.set(1, interval, 7u);
    parameters.set(1, enable, 4.0f);
    parameters.set(1, disable, 2.0f);
    HPX_TEST_EQ(rules.steal_half_for(1).interval, 7u);
    HPX_TEST_EQ(rules.steal_half_for(1).enable_ratio, 4.0f);
    HPX_TEST_EQ(rules.steal_half_for(1).disable_ratio, 2.0f);
    HPX_TEST_EQ(rules.steal_half_for(0).interval, 65535u);
    HPX_TEST_EQ(rules.steal_half_for(0).enable_ratio, 100.0f);
}

// the defaults of the configuration, and values out of range, are taken as
// they are registered
void test_tuned_defaults_and_out_of_range()
{
    policies::thread_queue_init_parameters const init{};
    {
        policies::tuned_workrequesting_rules rules(1);
        rules.register_parameters(
            init, policies::scheduling_policy_init_parameters{});
        steal_half_settings const sh = rules.steal_half_for(0);
        HPX_TEST_EQ(sh.interval, 25u);
        HPX_TEST_EQ(sh.enable_ratio, 2.0f);
        HPX_TEST_EQ(sh.disable_ratio, 1.0f);
    }
    {
        policies::scheduling_policy_init_parameters policy_init;
        policy_init.steal_adaptive_interval_ = 0;
        policy_init.steal_half_enable_ratio_ = 500.0f;
        policy_init.steal_half_disable_ratio_ = -3.0f;

        policies::tuned_workrequesting_rules rules(1);
        rules.register_parameters(init, policy_init);
        steal_half_settings const sh = rules.steal_half_for(0);
        HPX_TEST_EQ(sh.interval, 1u);
        HPX_TEST_EQ(sh.enable_ratio, 100.0f);
        HPX_TEST_EQ(sh.disable_ratio, 0.0f);
    }
}

int main()
{
    test_next_steal_half();
    test_next_steal_half_from_counts();
    test_tuned_registration();
    test_tuned_defaults_and_out_of_range();

    return hpx::util::report_errors();
}
