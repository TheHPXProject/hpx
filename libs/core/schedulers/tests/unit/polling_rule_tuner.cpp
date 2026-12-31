//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The tuner part polling-rule decides k of load=k (hpx.polling_workers) from
// the polls of the holders of the polling role: derive_polling_k on windows
// given by hand, the part on counters, holders and polls driven by hand (no
// runtime), the part combined with adaptive-spin and record in two orders, its
// entries, and the part in the tuned scheduler.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace policies = hpx::threads::policies;
using rule = policies::polling_rule_tuner;

namespace {

    int argc_ = 0;
    char** argv_ = nullptr;

    // a window of four updates with so many polls and holders per update,
    // saturated in the given number of them
    rule::window make_window(std::uint64_t const polls,
        std::uint64_t const holders, std::uint32_t const saturated = 4)
    {
        return rule::window{polls * 4, holders * 4, 4, saturated};
    }

    void test_derive()
    {
        rule::margins const m{0.75, 0.9, 2.0};
        // a free holder polls 1000 times per update
        double const f = 1000.0;

        // the holders poll less than 750 times each and less than 2000
        // times together: as many holders as poll 2000 times at the polls
        // of each (ceil(2000 / 400) = 5, ceil(2000 / 500) = 4), at least one
        // more, up to k_max
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(400, 1), 1, 16, m, f), 5u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(1500, 3), 3, 16, m, f), 4u);
        // two holders at k = 3 (saturated by hand): ceil(2000 / 700) = 3,
        // still one more
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(1400, 2), 3, 16, m, f), 4u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(400, 1), 1, 3, m, f), 3u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(100, 1), 1, 16, m, f), 16u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(400, 4), 4, 4, m, f), 4u);

        // each polls often enough (750 or more): k stays
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(800, 1), 1, 16, m, f), 1u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(1600, 2), 2, 16, m, f), 2u);

        // together often enough (2000), and with one fewer not (3 * 2400 <
        // 4 * 2000): k stays
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(2400, 4), 4, 16, m, f), 4u);

        // one fewer still polls often enough (4 * 2600 >= 5 * 2000): one
        // holder fewer
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(2600, 5), 5, 16, m, f), 4u);

        // each polls at least 900 times, they wait for the network: one
        // holder fewer, down to 1
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(1900, 2), 2, 16, m, f), 1u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(1000, 1), 1, 16, m, f), 1u);

        // not saturated (at least k holders in fewer than three quarters of
        // the updates): k limits nothing, it stays; in three of four the
        // polls decide
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(400, 1, 2), 2, 16, m, f), 2u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(400, 1, 3), 1, 16, m, f), 5u);

        // without the polls of a free holder, or without holders, the polls
        // decide nothing
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(400, 1), 1, 16, m, 0.0), 1u);
        HPX_TEST_EQ(rule::derive_polling_k(make_window(0, 0), 1, 16, m, f), 1u);

        // an empty window decides nothing
        HPX_TEST_EQ(rule::derive_polling_k(rule::window{}, 16, 16, m, f), 16u);
    }

    ///////////////////////////////////////////////////////////////////////
    // The settings and counters of a scheduler of num_workers workers, with
    // the holders of the role and their polls driven by hand.
    constexpr std::size_t num_workers = 8;

    struct scheduler_state
    {
        // max_holders: the largest value of the setting, the workers that do
        // background work
        explicit scheduler_state(std::uint32_t const configured = 0,
            std::uint32_t const max_holders = num_workers)
          : parameters(num_workers)
          , counters(num_workers)
        {
            parameters.add(
                "hpx.min_idle_backoff_time", 0.0f, 100000.0f, true, 50.0f);
            polling_workers = parameters.add("hpx.polling_workers",
                std::uint32_t(0), max_holders, false, configured);
            counters.watch_polling_role(
                role,
                [](void const* context) noexcept {
                    return static_cast<std::atomic<std::uint32_t> const*>(
                        context)
                        ->load();
                },
                &polls);
        }

        // so many more polls by the holders
        void add_polls(std::uint32_t const n)
        {
            polls += n;
        }

        // the holders now
        void set_role(std::uint32_t const holders)
        {
            role.store(holders);
        }

        [[nodiscard]] std::uint32_t k() const
        {
            return parameters.get<std::uint32_t>(polling_workers);
        }

        policies::scheduler_tuning_parameters parameters;
        policies::scheduler_tuning_counters counters;
        std::atomic<std::uint32_t> role{0};
        std::atomic<std::uint32_t> polls{0};
        std::size_t polling_workers =
            policies::scheduler_tuning_parameters::npos;
    };

    void test_part()
    {
        // starts at 1 (all), its period once attached
        {
            scheduler_state s;
            rule part(std::chrono::milliseconds(10));
            HPX_TEST_EQ(part.period().count(), 0);
            part.attach(s.parameters);
            HPX_TEST_EQ(s.k(), static_cast<std::uint32_t>(1));
            HPX_TEST_EQ(part.period().count(), 10);
        }

        // at load=8 the first update only reads; then windows of four
        // updates in which the 8 holders poll 1000 times each: that is what
        // a free holder does, they wait for the network. With lower_after
        // = 1 the first window lowers k by one, by default the fourth in a
        // row does
        for (std::uint32_t const lower_after : {1u, 4u})
        {
            scheduler_state s(8);
            rule part(std::chrono::milliseconds(10), 4, rule::margins{}, 0,
                lower_after);
            part.attach(s.parameters);
            HPX_TEST_EQ(s.k(), static_cast<std::uint32_t>(8));
            part.update(s.counters, s.parameters);
            for (std::uint32_t window = 1; window <= lower_after; ++window)
            {
                for (int i = 0; i != 4; ++i)
                {
                    s.set_role(8);
                    s.add_polls(8000);
                    part.update(s.counters, s.parameters);
                }
                HPX_TEST_EQ(s.k(), window < lower_after ? 8u : 7u);
            }
            HPX_TEST_EQ(part.free_polls(), 1000.0);
        }

        // a window that doesn't ask for fewer holders (4 of 8 hold the
        // role: k limits nothing) starts the count of windows in a row again
        {
            scheduler_state s(8);
            rule part(std::chrono::milliseconds(10));
            part.attach(s.parameters);
            part.update(s.counters, s.parameters);
            for (std::uint32_t const holders : {8u, 8u, 8u, 4u, 8u, 8u, 8u})
            {
                for (int i = 0; i != 4; ++i)
                {
                    s.set_role(holders);
                    s.add_polls(1000 * holders);
                    part.update(s.counters, s.parameters);
                }
                HPX_TEST_EQ(s.k(), std::uint32_t(8));
            }
            for (int i = 0; i != 4; ++i)
            {
                s.set_role(8);
                s.add_polls(8000);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(s.k(), std::uint32_t(7));
        }

        // a free holder polls 1000 times per update; then the holders poll
        // 400 times each: the next window raises k to 5 (5 * 400 = 2000
        // polls together), and it stays there
        {
            scheduler_state s;
            rule part(std::chrono::milliseconds(10));
            part.attach(s.parameters);
            part.update(s.counters, s.parameters);
            for (int i = 0; i != 4; ++i)
            {
                s.set_role(1);
                s.add_polls(1000);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(s.k(), std::uint32_t(1));
            for (int i = 0; i != 40; ++i)
            {
                s.set_role(s.k());
                s.add_polls(400 * s.k());
                part.update(s.counters, s.parameters);
                if (i == 3)
                {
                    HPX_TEST_EQ(s.k(), std::uint32_t(5));
                }
            }
            HPX_TEST_EQ(s.k(), std::uint32_t(5));
        }

        // a window in which holders leave doesn't set the polls of a free
        // holder: its polls would count for fewer holders than polled,
        // whether none are left at an update or fewer
        {
            scheduler_state s;
            rule part(std::chrono::milliseconds(10));
            part.attach(s.parameters);
            part.update(s.counters, s.parameters);
            for (std::uint32_t const holders : {1u, 1u, 1u, 1u})
            {
                s.set_role(holders);
                s.add_polls(1000);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(part.free_polls(), 1000.0);
            for (std::uint32_t const holders : {1u, 0u, 0u, 0u})
            {
                s.set_role(holders);
                s.add_polls(1000);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(part.free_polls(), 1000.0);
            for (std::uint32_t const holders : {2u, 2u, 2u, 1u})
            {
                s.set_role(holders);
                s.add_polls(2000);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(part.free_polls(), 1000.0);

            // the change before a window's first update counts too: its
            // polls are those since the window before (two holders), here
            // 5000 for one holder in four updates
            for (int i = 0; i != 4; ++i)
            {
                s.set_role(2);
                s.add_polls(2000);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(part.free_polls(), 1000.0);
            for (std::uint32_t const polls : {2000u, 1000u, 1000u, 1000u})
            {
                s.set_role(1);
                s.add_polls(polls);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(part.free_polls(), 1000.0);
        }

        // the polls wrap around at 2^32: the counts across the wrap are
        // right
        {
            scheduler_state s;
            s.polls = 0xffffff00u;
            rule part(std::chrono::milliseconds(10));
            part.attach(s.parameters);
            part.update(s.counters, s.parameters);
            for (int i = 0; i != 4; ++i)
            {
                s.set_role(1);
                s.add_polls(1000);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(part.free_polls(), 1000.0);
        }

        // starts at load=k as configured, at most polling-rule.max
        {
            scheduler_state s(3);
            rule part(std::chrono::milliseconds(10));
            part.attach(s.parameters);
            HPX_TEST_EQ(s.k(), std::uint32_t(3));
        }
        {
            scheduler_state s(3);
            rule part(std::chrono::milliseconds(10), 4, rule::margins{}, 2);
            part.attach(s.parameters);
            HPX_TEST_EQ(s.k(), std::uint32_t(2));
        }

        // no more holders than the setting allows (the workers that do
        // background work, fewer than the pool's workers here)
        {
            scheduler_state s(8, 3);
            rule part(std::chrono::milliseconds(10));
            part.attach(s.parameters);
            HPX_TEST_EQ(s.k(), std::uint32_t(3));
            // free holders, then holders kept from polling by their tasks:
            // the rule would raise k, but not above the setting's largest
            for (int i = 0; i != 40; ++i)
            {
                s.set_role(3);
                s.add_polls(i < 8 ? 3000 : 300);
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(s.k(), std::uint32_t(3));
        }

        // without the setting (another scheduler) the part has no period
        {
            policies::scheduler_tuning_parameters parameters(2);
            rule part(std::chrono::milliseconds(10));
            part.attach(parameters);
            HPX_TEST_EQ(part.period().count(), 0);
        }

        // without a role to watch the updates do nothing
        {
            policies::scheduler_tuning_parameters parameters(num_workers);
            std::size_t const id =
                parameters.add("hpx.polling_workers", std::uint32_t(0),
                    std::uint32_t(num_workers), false, std::uint32_t(0));
            policies::scheduler_tuning_counters counters(num_workers);
            rule part(std::chrono::milliseconds(10));
            part.attach(parameters);
            for (int i = 0; i != 10; ++i)
            {
                part.update(counters, parameters);
            }
            HPX_TEST_EQ(parameters.get<std::uint32_t>(id),
                static_cast<std::uint32_t>(1));
        }
    }

    ///////////////////////////////////////////////////////////////////////
    // adaptive-spin, polling-rule and record give the same settings in any
    // order: the settings after each of 40 updates of the same counters
    std::vector<std::pair<std::uint32_t, float>> run_parts(bool const reversed)
    {
        scheduler_state s;
        std::ostringstream out;
        std::vector<std::unique_ptr<policies::scheduler_tuner_part>> parts;
        parts.push_back(std::make_unique<policies::adaptive_spin_tuner>(
            std::chrono::milliseconds(100)));
        parts.push_back(std::make_unique<rule>(std::chrono::milliseconds(10)));
        parts.push_back(std::make_unique<policies::record_tuner>(
            out, std::chrono::milliseconds(100)));
        if (reversed)
        {
            std::swap(parts.front(), parts.back());
        }
        policies::scheduler_tuner tuner(std::move(parts));
        tuner.attach(s.parameters);
        HPX_TEST_EQ(tuner.update_period().count(), 10);

        std::size_t const spin = s.parameters.find("hpx.min_idle_backoff_time");
        std::vector<std::pair<std::uint32_t, float>> seen;
        for (std::uint32_t i = 0; i != 40; ++i)
        {
            // long idle periods on every worker, and holders that are free,
            // then kept from polling by their tasks, then free again
            for (std::size_t w = 0; w != num_workers; ++w)
            {
                for (int n = 0; n != 4; ++n)
                {
                    s.counters.add_step(
                        w, policies::scheduler_step_counter::woken_up, 9);
                }
            }
            s.set_role(s.k());
            s.add_polls((i >= 4 && i < 20 ? 100 : 1000) * s.k());
            tuner.update(s.counters, s.parameters);
            seen.emplace_back(s.k(), s.parameters.get<float>(0, spin));
        }
        return seen;
    }

    void test_orders()
    {
        auto const seen = run_parts(false);
        HPX_TEST(seen == run_parts(true));
        // the rule raised k while the holders were kept from polling and
        // lowered it once they were free
        auto const most = std::max_element(seen.begin(), seen.end())->first;
        HPX_TEST_LT(static_cast<std::uint32_t>(1), most);
        HPX_TEST_LT(seen.back().first, most);
    }

    ///////////////////////////////////////////////////////////////////////
    void test_entries()
    {
        auto const fails = [](std::string_view const key,
                               std::string const& value) {
            policies::scheduler_tuner_context context;
            context.lookup = [key, value](std::string_view k,
                                 std::string_view default_value) {
                return k == key ? value : std::string(default_value);
            };
            try
            {
                [[maybe_unused]] auto t =
                    policies::create_scheduler_tuner("polling-rule", context);
            }
            catch (hpx::exception const& e)
            {
                return e.get_error() == hpx::error::bad_parameter;
            }
            return false;
        };
        HPX_TEST(!fails("polling-rule.period", "20"));
        HPX_TEST(fails("polling-rule.period", "0"));
        HPX_TEST(fails("polling-rule.window", "0"));
        HPX_TEST(fails("polling-rule.window", "four"));
        HPX_TEST(fails("polling-rule.busy", "0.95"));
        HPX_TEST(fails("polling-rule.free", "0.5"));
        HPX_TEST(fails("polling-rule.target", "-1"));
        HPX_TEST(!fails("polling-rule.target", "3"));
        HPX_TEST(fails("polling-rule.lower_after", "0"));
        HPX_TEST(!fails("polling-rule.lower_after", "2"));
        HPX_TEST(fails("polling-rule.max", "-1"));
        HPX_TEST(!fails("polling-rule.max", "2"));

        // the parts of a list
        auto const names = policies::scheduler_tuner_part_names(
            " adaptive-spin,static,,record ");
        HPX_TEST_EQ(names.size(), std::size_t(2));
        HPX_TEST(names.size() == 2 && names[0] == "adaptive-spin" &&
            names[1] == "record");
    }

    ///////////////////////////////////////////////////////////////////////
    // In the tuned scheduler: polling-rule starts k at 1, or at load=k (at
    // most polling-rule.max and the workers that do background work), and
    // the scheduler takes it
    std::size_t expected_k = 0;

    // a pool without background work of its own: with networking its
    // workers do the network's (up to hpx.max_background_threads, here 2),
    // without it none of them, which allows one holder
    bool expect_network_workers = false;

    int check_k()
    {
        if (expect_network_workers)
        {
            expected_k =
                hpx::get_runtime().get_config().enable_networking() ? 2 : 1;
        }
        // at most as many as there are workers (the tests may run on fewer
        // than hpx.os_threads asks for)
        expected_k = (std::min) (expected_k, hpx::get_os_thread_count());
        auto const& scheduler =
            *hpx::threads::get_self_id_data()->get_scheduler_base();
        HPX_TEST(
            scheduler.get_polling_workers() == policies::polling_workers::load);
        HPX_TEST_EQ(scheduler.get_polling_workers_count(), expected_k);
        return hpx::local::finalize();
    }

    // background: the pool has background work of its own, so that all its
    // workers do background work (the local runtime has no network's)
    void run(std::vector<std::string> cfg, std::size_t const k,
        bool const background = true)
    {
        expected_k = k;
        hpx::local::init_params init_args;
        cfg.emplace_back("hpx.os_threads=4");
        cfg.emplace_back("hpx.scheduler_tuner=polling-rule");
        // no decision while the test runs
        cfg.emplace_back("hpx.scheduler_tuner.polling-rule.window=1000000");
        init_args.cfg = std::move(cfg);
        init_args.rp_callback =
            [background](hpx::resource::partitioner& rp,
                hpx::program_options::variables_map const&) {
                rp.create_thread_pool("default",
                    hpx::resource::scheduling_policy::local_priority_tuned_fifo,
                    hpx::threads::policies::scheduler_mode::default_,
                    background ? hpx::resource::background_work_function(
                                     [](std::size_t) { return false; }) :
                                 hpx::resource::background_work_function());
            };
        HPX_TEST_EQ(hpx::local::init(check_k, argc_, argv_, init_args), 0);
    }
}    // namespace

int main(int argc, char* argv[])
{
    argc_ = argc;
    argv_ = argv;

    test_derive();
    test_part();
    test_orders();
    test_entries();

    run({"hpx.polling_workers=all"}, 1);
    run({"hpx.polling_workers=load=2"}, 2);
    run({"hpx.polling_workers=load=4",
            "hpx.scheduler_tuner.polling-rule.max=3"},
        3);
    // only the workers that do background work hold the role
    expect_network_workers = true;
    run({"hpx.polling_workers=load=4", "hpx.max_background_threads=2"}, 0,
        false);
    expect_network_workers = false;

    return hpx::util::report_errors();
}
