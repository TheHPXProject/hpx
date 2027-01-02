//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tuning.hpp>

#include <hpx/hpx_main.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace tuning = hpx::tuning;

namespace {

    tuning::summary at(double const median)
    {
        tuning::summary s;
        s.count = 1;
        s.min = s.q1 = s.median = s.q3 = s.p90 = s.max = median;
        return s;
    }

    // timed waits of 1, 2, 4 ... 1024 us that last at least the given time
    std::vector<tuning::timed_wait> waits(double const shortest)
    {
        std::vector<tuning::timed_wait> w;
        for (double r = 1.0; r <= 1024.0; r *= 2.0)
            w.push_back(tuning::timed_wait{r, at(r < shortest ? shortest : r)});
        return w;
    }

    tuning::tuned_setting const& find(
        std::vector<tuning::tuned_setting> const& s, std::string const& key)
    {
        for (auto const& setting : s)
        {
            if (setting.key == key)
                return setting;
        }
        HPX_TEST_MSG(false, key.c_str());
        return s.front();
    }
}    // namespace

// a Linux timer slack of about 55 us and a wake cost of 18 us: the spin
// is the shortest sleep, the longest step stays the default
void test_linux_like()
{
    tuning::idle_measurements m;
    m.timed_waits = waits(55.2);
    m.wake.asleep_us = at(22.0);
    m.wake.spinning_us = at(4.0);

    HPX_TEST_EQ(tuning::shortest_sleep_us(m.timed_waits), 55.2);
    HPX_TEST_EQ(tuning::wake_cost_us(m.wake), 18.0);

    auto const s = tuning::derive_idle_settings(m);
    HPX_TEST_EQ(find(s, "hpx.min_idle_backoff_time").value, std::string("55"));
    HPX_TEST(!find(s, "hpx.min_idle_backoff_time").is_default);
    HPX_TEST_EQ(
        find(s, "hpx.max_idle_backoff_time").value, std::string("1000"));
    HPX_TEST(find(s, "hpx.max_idle_backoff_time").is_default);
}

// Windows: every timed wait lasts a millisecond or more, longer than the
// default longest step (a coarse timer); the longest step grows to the
// shortest sleep rounded up to whole milliseconds, the spin stays the default,
// as a notification wakes a sleeping worker long before its timed wait would
// end
void test_windows_like()
{
    tuning::idle_measurements m;
    m.timed_waits = waits(1100.4);
    m.wake.asleep_us = at(30.0);
    m.wake.spinning_us = at(1.0);

    auto const s = tuning::derive_idle_settings(m);
    HPX_TEST_EQ(
        find(s, "hpx.max_idle_backoff_time").value, std::string("2000"));
    HPX_TEST(find(s, "hpx.max_idle_backoff_time").reason.find("rounded") !=
        std::string::npos);
    HPX_TEST_EQ(find(s, "hpx.min_idle_backoff_time").value, std::string("50"));
    HPX_TEST(find(s, "hpx.min_idle_backoff_time").is_default);
    HPX_TEST(find(s, "hpx.min_idle_backoff_time").reason.find("coarse") !=
        std::string::npos);
}

// the 15.6 ms tick of Windows' default timer, and a wake cost of 108 us as
// measured on a 32 core Windows machine
void test_windows_timer_tick()
{
    tuning::idle_measurements m;
    m.timed_waits = waits(15821.5);
    m.wake.asleep_us = at(110.2);
    m.wake.spinning_us = at(1.8);

    auto const s = tuning::derive_idle_settings(m);
    HPX_TEST_EQ(
        find(s, "hpx.max_idle_backoff_time").value, std::string("16000"));
    HPX_TEST_EQ(find(s, "hpx.min_idle_backoff_time").value, std::string("50"));
    // the reason records the wake cost
    HPX_TEST(find(s, "hpx.min_idle_backoff_time").reason.find("108.4") !=
        std::string::npos);
    // no timer resolution known: the reason names none
    HPX_TEST(
        find(s, "hpx.max_idle_backoff_time").reason.find("timer resolution") ==
        std::string::npos);
}

// the timer resolution the waits were measured under is named in the
// longest step's reason, and changes no value
void test_timer_resolution_in_reason()
{
    tuning::idle_measurements m;
    m.timed_waits = waits(15821.5);
    m.wake.asleep_us = at(110.2);
    m.wake.spinning_us = at(1.8);
    m.timer_resolution_us = 15625.0;

    auto const s = tuning::derive_idle_settings(m);
    HPX_TEST_EQ(
        find(s, "hpx.max_idle_backoff_time").value, std::string("16000"));
    HPX_TEST(find(s, "hpx.max_idle_backoff_time")
                 .reason.find("under a timer resolution of 15625.0 us") !=
        std::string::npos);
}

// a shortest sleep of exactly the default longest step is not a coarse
// timer: the spin is the shortest sleep
void test_sleep_at_longest_step()
{
    tuning::idle_measurements m;
    m.timed_waits = waits(1000.0);
    m.wake.asleep_us = at(30.0);
    m.wake.spinning_us = at(1.0);

    auto const s = tuning::derive_idle_settings(m);
    HPX_TEST_EQ(
        find(s, "hpx.min_idle_backoff_time").value, std::string("1000"));
}

// a wake costing more than the shortest sleep lengthens the spin
void test_expensive_wake()
{
    tuning::idle_measurements m;
    m.timed_waits = waits(50.0);
    m.wake.asleep_us = at(130.0);
    m.wake.spinning_us = at(10.0);

    auto const s = tuning::derive_idle_settings(m);
    HPX_TEST_EQ(find(s, "hpx.min_idle_backoff_time").value, std::string("120"));
}

// the tuner's settings: adaptive-spin gets the wake cost with one decimal,
// none where the wake up wasn't measured; the other tuners get nothing
void test_tuner_settings()
{
    tuning::idle_measurements m;
    m.timed_waits = waits(50.0);
    m.wake.asleep_us = at(85.75);
    m.wake.spinning_us = at(10.0);

    auto const adaptive = tuning::derive_tuner_settings(m, "adaptive-spin");
    HPX_TEST_EQ(adaptive.size(), std::size_t(1));
    HPX_TEST_EQ(
        find(adaptive, "hpx.scheduler_tuner.adaptive-spin.wake_cost").value,
        std::string("75.8"));
    HPX_TEST(!adaptive.front().is_default);

    HPX_TEST(tuning::derive_tuner_settings(m, "static").empty());
    HPX_TEST(tuning::derive_tuner_settings(m, "none").empty());

    // not measured: a wake cost of 0
    tuning::idle_measurements const none;
    HPX_TEST(tuning::derive_tuner_settings(none, "adaptive-spin").empty());
}

// the wake cost written keeps wake_cost / spin_weight between 200 and 400 us,
// with the measured weight or the tuner's default (0.25); the reason gives
// the measured cost
void test_break_even()
{
    auto const wake_of = [](double const asleep, double const weight) {
        tuning::idle_measurements m;
        m.timed_waits = waits(50.0);
        m.wake.asleep_us = at(asleep);
        m.wake.spinning_us = at(0.5);
        if (weight >= 0.0)
        {
            m.spin.neighbour = weight;
            m.spin.neighbour_p = 0.001;
            m.spin.all_others = 0.0;
            m.spin.all_others_p = 1.0;
            m.spin.spinning_cores = 31;
        }
        return find(tuning::derive_tuner_settings(m, "adaptive-spin"),
            "hpx.scheduler_tuner.adaptive-spin.wake_cost");
    };

    // a fast wake up at the smallest weight (7.3 us, 0.10: 73 us) is priced
    // at 200 times the weight
    tuning::tuned_setting const fast = wake_of(7.8, 0.10);
    HPX_TEST_EQ(fast.value, std::string("20.0"));
    HPX_TEST(fast.reason.find("wake cost 7.3 us") != std::string::npos);
    HPX_TEST(fast.reason.find("priced at 20.0 us") != std::string::npos);

    // a slow one (381 us at 0.10: 3810 us) at 400 times the weight
    HPX_TEST_EQ(wake_of(381.5, 0.10).value, std::string("40.0"));

    // within the range it is the measured cost (75.8 us at the default 0.25:
    // 303 us), and the reason says nothing more
    tuning::tuned_setting const within = wake_of(76.3, -1.0);
    HPX_TEST_EQ(within.value, std::string("75.8"));
    HPX_TEST(within.reason.find("priced") == std::string::npos);

    // without a measured weight, the tuner's default: 10 us at 0.25 (40 us)
    // is priced at 50 us
    HPX_TEST_EQ(wake_of(10.5, -1.0).value, std::string("50.0"));

    // a minimum weight of 0 and no slowdown: the weight written is 0.01, not
    // 0, and the price stays within the range against it (7.3 us at 0.01:
    // 730 us, priced at 4.0 us)
    tuning::idle_measurements m;
    m.timed_waits = waits(50.0);
    m.wake.asleep_us = at(7.8);
    m.wake.spinning_us = at(0.5);
    m.spin.neighbour = 0.0;
    m.spin.neighbour_p = 1.0;
    m.spin.all_others = 0.0;
    m.spin.all_others_p = 1.0;
    m.spin.spinning_cores = 31;
    tuning::tuner_rule_options no_minimum;
    no_minimum.min_spin_weight = 0.0;
    auto const s =
        tuning::derive_tuner_settings(m, "adaptive-spin", no_minimum);
    HPX_TEST_EQ(find(s, "hpx.scheduler_tuner.adaptive-spin.spin_weight").value,
        std::string("0.01"));
    HPX_TEST_EQ(find(s, "hpx.scheduler_tuner.adaptive-spin.wake_cost").value,
        std::string("4.0"));
}

// the spin weight: the larger significant slowdown of one neighbouring core
// and all other cores spinning (the sibling doesn't count), at least the
// minimum; none where it wasn't measured
void test_spin_weight()
{
    tuning::idle_measurements m;
    m.spin.neighbour = 0.04;
    m.spin.neighbour_p = 0.01;
    m.spin.all_others = 0.31;
    m.spin.all_others_p = 0.001;
    m.spin.sibling = 0.9;
    m.spin.sibling_p = 0.0001;
    m.spin.spinning_cores = 31;
    auto const s = tuning::derive_tuner_settings(m, "adaptive-spin");
    HPX_TEST_EQ(find(s, "hpx.scheduler_tuner.adaptive-spin.spin_weight").value,
        std::string("0.31"));

    // a slowdown the rank test doesn't tell from the variation doesn't count
    m.spin.all_others_p = 0.2;
    m.spin.neighbour = 0.12;
    HPX_TEST_EQ(find(tuning::derive_tuner_settings(m, "adaptive-spin"),
                    "hpx.scheduler_tuner.adaptive-spin.spin_weight")
                    .value,
        std::string("0.12"));
    m.spin.neighbour_p = 0.3;
    HPX_TEST_EQ(find(tuning::derive_tuner_settings(m, "adaptive-spin"),
                    "hpx.scheduler_tuner.adaptive-spin.spin_weight")
                    .value,
        std::string("0.10"));

    m.spin.neighbour = 0.0;
    m.spin.all_others = 0.02;
    m.spin.all_others_p = 0.01;
    auto const floor = tuning::derive_tuner_settings(m, "adaptive-spin");
    tuning::tuned_setting const w =
        find(floor, "hpx.scheduler_tuner.adaptive-spin.spin_weight");
    HPX_TEST_EQ(w.value, std::string("0.10"));
    HPX_TEST(w.reason.find("at least 0.10") != std::string::npos);

    tuning::tuner_rule_options options;
    options.min_spin_weight = 0.0;
    HPX_TEST_EQ(find(tuning::derive_tuner_settings(m, "adaptive-spin", options),
                    "hpx.scheduler_tuner.adaptive-spin.spin_weight")
                    .value,
        std::string("0.02"));

    // not measured (the default)
    tuning::idle_measurements const none;
    for (auto const& setting :
        tuning::derive_tuner_settings(none, "adaptive-spin"))
    {
        HPX_TEST(
            setting.key != "hpx.scheduler_tuner.adaptive-spin.spin_weight");
    }
}

// without measurements both settings keep their defaults and say why
void test_no_measurements()
{
    auto const s = tuning::derive_idle_settings(tuning::idle_measurements{});
    HPX_TEST_EQ(find(s, "hpx.min_idle_backoff_time").value, std::string("50"));
    HPX_TEST(find(s, "hpx.min_idle_backoff_time").is_default);
    HPX_TEST_EQ(
        find(s, "hpx.max_idle_backoff_time").value, std::string("1000"));
    HPX_TEST(find(s, "hpx.max_idle_backoff_time").is_default);
    HPX_TEST(!find(s, "hpx.min_idle_backoff_time").reason.empty());
}

// a child's workers: count of them at the given time of a run, in us
std::vector<double> workers(std::size_t const count, double const run_us)
{
    return std::vector<double>(count, run_us);
}

// the workers of both lists
std::vector<double> joined(std::vector<double> a, std::vector<double> b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

// 40 workers on two sockets of 20 cores: the low state's p90 is 939 us; the
// first worker of each domain runs 1946 us and doesn't count; three of five
// children are in the high state (1400 us) and one more in the low state
void test_cap_two_states()
{
    std::vector<double> const low =
        joined(workers(38, 939.0), workers(2, 1946.0));
    std::vector<double> const high = workers(40, 1400.0);
    std::vector<double> const low2 =
        joined(workers(38, 950.0), workers(2, 1900.0));

    auto const c = tuning::derive_idle_cap({high, low2, low, high, high});
    HPX_TEST_EQ(c.setting.key, std::string("hpx.fast_idle_cap_time"));
    HPX_TEST_EQ(c.setting.value, std::string("1033"));
    HPX_TEST(!c.setting.is_default);
    HPX_TEST_EQ(c.low_child, std::size_t(2));
    HPX_TEST_EQ(c.other_state, std::size_t(3));
    HPX_TEST_EQ(c.child_p90_us.size(), std::size_t(5));
    HPX_TEST_EQ(c.child_p90_us[2], 939.0);
    HPX_TEST_EQ(c.child_p90_us[0], 1400.0);
    // the cap sits between the states
    HPX_TEST_LT(939.0, std::stod(c.setting.value));
    HPX_TEST_LT(std::stod(c.setting.value), 1126.0);
    HPX_TEST(c.setting.reason.find("3 in a slower state") != std::string::npos);
    HPX_TEST_EQ(c.setting.reason.substr(0, 14), std::string("1.1 x 939.0 us"));
}

// 20 workers of one socket at 880 us: about 970 us
void test_cap_one_socket()
{
    auto const c =
        tuning::derive_idle_cap({workers(20, 880.0), workers(20, 1381.0)});
    HPX_TEST_EQ(c.setting.value, std::string("968"));
    HPX_TEST_EQ(c.other_state, std::size_t(1));
}

// a machine without a second state: every low-state run stays uncut
void test_cap_one_state()
{
    auto const c = tuning::derive_idle_cap(
        {joined(workers(16, 284.0), workers(1, 286.0)), workers(17, 281.0)});
    HPX_TEST_EQ(c.setting.value, std::string("309"));
    HPX_TEST_LT(286.0, std::stod(c.setting.value));
    HPX_TEST_EQ(c.low_child, std::size_t(1));
    HPX_TEST_EQ(c.other_state, std::size_t(0));
    HPX_TEST(c.setting.reason.find("slower state") == std::string::npos);
}

// cores of two kinds: the p90 is the slow cores', the fast cores are never
// cut
void test_cap_two_kinds_of_cores()
{
    auto const c = tuning::derive_idle_cap(
        {joined(workers(10, 148.0), workers(10, 417.0))});
    HPX_TEST_EQ(c.setting.value, std::string("459"));
}

// another margin
void test_cap_margin()
{
    tuning::idle_cap_options options;
    options.margin = 1.5;
    auto const c = tuning::derive_idle_cap(
        {workers(4, 100.0), workers(4, 140.0), workers(4, 160.0)}, options);
    HPX_TEST_EQ(c.setting.value, std::string("150"));
    HPX_TEST_EQ(c.other_state, std::size_t(1));
}

// without a measured run: no cap, and why
void test_cap_no_runs()
{
    auto const none = tuning::derive_idle_cap({});
    HPX_TEST_EQ(none.setting.value, std::string("0"));
    HPX_TEST(none.setting.is_default);
    HPX_TEST_EQ(none.low_child, std::size_t(0));
    HPX_TEST(!none.setting.reason.empty());

    auto const empty = tuning::derive_idle_cap({{}, {}});
    HPX_TEST_EQ(empty.setting.value, std::string("0"));
    HPX_TEST(empty.setting.is_default);
    HPX_TEST_EQ(empty.low_child, std::size_t(2));
    HPX_TEST(empty.setting.reason != none.setting.reason);

    // a child without runs doesn't count as the low state
    auto const one = tuning::derive_idle_cap({{}, workers(2, 500.0)});
    HPX_TEST_EQ(one.setting.value, std::string("550"));
    HPX_TEST_EQ(one.low_child, std::size_t(1));
    HPX_TEST_EQ(one.other_state, std::size_t(0));
}

// a child run without a cap in the slower state (part of a pool's runs
// above 1.35 times the low state's): the cap is written
void test_cap_slower_state_seen()
{
    std::vector<double> const low =
        joined(workers(38, 939.0), workers(2, 1946.0));
    auto const c = tuning::derive_idle_cap(
        {low, workers(40, 960.0)}, {workers(40, 3800.0), workers(40, 4100.0)});
    HPX_TEST_EQ(c.setting.value, std::string("1033"));
    HPX_TEST(!c.setting.is_default);
    HPX_TEST_EQ(c.uncapped_p90_us.size(), std::size_t(2));
    HPX_TEST_EQ(c.uncapped_p90_us[1], 4100.0);
    HPX_TEST_EQ(c.slower_state, std::size_t(2));
    HPX_TEST(c.setting.reason.find(
                 "without a cap 2 of 2 children in a "
                 "slower state (p90 up to 4100.0 us)") != std::string::npos);

    // one of them is enough
    auto const one = tuning::derive_idle_cap(
        {workers(20, 785.0)}, {workers(20, 800.0), workers(20, 1600.0)});
    HPX_TEST_EQ(one.setting.value, std::string("864"));
    HPX_TEST_EQ(one.slower_state, std::size_t(1));
}

// without a cap the runs stay near the low state's: no cap, and why; runs up
// to 1.35 times the low state's still count as the low state
void test_cap_no_slower_state()
{
    auto const c = tuning::derive_idle_cap(
        {workers(20, 785.0)}, {workers(20, 1000.0), workers(20, 1050.0)});
    HPX_TEST_EQ(c.setting.key, std::string("hpx.fast_idle_cap_time"));
    HPX_TEST_EQ(c.setting.value, std::string("0"));
    HPX_TEST(c.setting.is_default);
    HPX_TEST_EQ(c.slower_state, std::size_t(0));
    HPX_TEST_EQ(c.uncapped_p90_us.size(), std::size_t(2));
    HPX_TEST_EQ(
        c.setting.reason.substr(0, 16), std::string("no slower state:"));
    HPX_TEST(c.setting.reason.find("1050.0 us in 2 children, within 1.35 x "
                                   "785.0 us") != std::string::npos);
    // what the runs under a cap gave is kept
    HPX_TEST_EQ(c.low_child, std::size_t(0));
    HPX_TEST_EQ(c.child_p90_us[0], 785.0);

    // another ratio
    tuning::idle_cap_options options;
    options.slower_state_ratio = 1.3;
    auto const lower = tuning::derive_idle_cap(
        {workers(20, 785.0)}, {workers(20, 1050.0)}, options);
    HPX_TEST_EQ(lower.setting.value, std::string("864"));
    HPX_TEST_EQ(lower.slower_state, std::size_t(1));
}

// the check's edge cases: no children without a cap (unchecked), none of
// them with a run (no cap), no runs under a cap (no cap, unchanged)
void test_cap_uncapped_edge_cases()
{
    auto const unchecked =
        tuning::derive_idle_cap({workers(20, 785.0)}, {}, {});
    HPX_TEST_EQ(unchecked.setting.value, std::string("864"));
    HPX_TEST(unchecked.uncapped_p90_us.empty());

    auto const no_runs = tuning::derive_idle_cap(
        {workers(20, 785.0)}, std::vector<std::vector<double>>(2));
    HPX_TEST_EQ(no_runs.setting.value, std::string("0"));
    HPX_TEST(no_runs.setting.is_default);
    HPX_TEST(no_runs.setting.reason.find("without a cap") != std::string::npos);

    auto const no_capped_runs =
        tuning::derive_idle_cap({{}}, {workers(20, 4000.0)});
    HPX_TEST_EQ(no_capped_runs.setting.value, std::string("0"));
    HPX_TEST_EQ(no_capped_runs.setting.reason,
        tuning::derive_idle_cap({{}}).setting.reason);
    // what the child without a cap measured is kept all the same
    HPX_TEST_EQ(no_capped_runs.uncapped_p90_us.size(), std::size_t(1));
    HPX_TEST_EQ(no_capped_runs.uncapped_p90_us[0], 4000.0);
    HPX_TEST_EQ(no_capped_runs.slower_state, std::size_t(0));
}

int main()
{
    test_cap_two_states();
    test_cap_one_socket();
    test_cap_one_state();
    test_cap_two_kinds_of_cores();
    test_cap_margin();
    test_cap_no_runs();
    test_cap_slower_state_seen();
    test_cap_no_slower_state();
    test_cap_uncapped_edge_cases();

    test_linux_like();
    test_windows_like();
    test_windows_timer_tick();
    test_timer_resolution_in_reason();
    test_sleep_at_longest_step();
    test_expensive_wake();
    test_no_measurements();
    test_tuner_settings();
    test_spin_weight();
    test_break_even();
    return hpx::util::report_errors();
}
