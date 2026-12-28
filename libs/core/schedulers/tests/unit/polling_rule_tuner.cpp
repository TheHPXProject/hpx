//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The tuner part polling-rule decides k of load=k (hpx.polling_workers) from
// the takes of the polling role: derive_polling_k on windows given by hand,
// the part on counters and a role word driven by hand (no runtime), the part
// combined with adaptive-spin and record in two orders, its entries, and the
// part in the tuned scheduler.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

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
using word = policies::detail::polling_role_word;

namespace {

    int argc_ = 0;
    char** argv_ = nullptr;

    // a window of four updates, saturated in the given number of them
    rule::window make_window(std::uint64_t const takes,
        std::uint64_t const sleeps = 0, std::uint64_t const ended = 0,
        std::uint32_t const saturated = 4)
    {
        return rule::window{takes, sleeps, ended, 4, saturated};
    }

    void test_derive()
    {
        rule::margins const m{10.0, 40.0};

        // rarely pulled away (fewer than k * 4 * 10 takes): halve k, down to
        // 1
        HPX_TEST_EQ(rule::derive_polling_k(make_window(0), 16, 16, m), 8u);
        HPX_TEST_EQ(rule::derive_polling_k(make_window(0), 3, 16, m), 2u);
        HPX_TEST_EQ(rule::derive_polling_k(make_window(0), 1, 16, m), 1u);
        HPX_TEST_EQ(rule::derive_polling_k(make_window(159), 4, 16, m), 2u);
        HPX_TEST_EQ(rule::derive_polling_k(make_window(160), 4, 16, m), 4u);

        // the sleeps don't count as takes
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(1000, 900), 4, 16, m), 2u);

        // never below what the takes need (ceil(479 / (4 * 40)) = 3)
        rule::margins const close{30.0, 40.0};
        HPX_TEST_EQ(rule::derive_polling_k(make_window(479), 4, 16, close), 3u);

        // pulled away all the time (more than k * 4 * 40 takes) with more
        // idle periods ending: one more holder, up to k_max
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(161, 0, 200), 1, 4, m), 2u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(161, 0, 100), 1, 4, m), 1u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(1000, 0, 2000), 4, 4, m), 4u);

        // between the margins k stays
        HPX_TEST_EQ(rule::derive_polling_k(make_window(320), 2, 4, m), 2u);

        // not saturated (at least k holders in fewer than three quarters of
        // the updates): k limits nothing, it stays
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(0, 0, 0, 2), 16, 16, m), 16u);
        HPX_TEST_EQ(
            rule::derive_polling_k(make_window(0, 0, 0, 3), 16, 16, m), 8u);

        // an empty window decides nothing
        HPX_TEST_EQ(rule::derive_polling_k(rule::window{}, 16, 16, m), 16u);
    }

    ///////////////////////////////////////////////////////////////////////
    // The settings and counters of a scheduler of num_workers workers, with
    // a role word driven by hand.
    constexpr std::size_t num_workers = 8;

    struct scheduler_state
    {
        explicit scheduler_state(std::uint32_t const configured = 0)
          : parameters(num_workers)
          , counters(num_workers)
        {
            parameters.add(
                "hpx.min_idle_backoff_time", 0.0f, 100000.0f, true, 50.0f);
            polling_workers =
                parameters.add("hpx.polling_workers", std::uint32_t(0),
                    std::uint32_t(num_workers), false, configured);
            counters.watch_polling_role(role);
        }

        // the holders now, and so many more takes
        void set_role(std::uint32_t const holders, std::uint32_t const takes)
        {
            std::uint64_t const current = role.load();
            role.store((current & ~std::uint64_t(0xffff'ffffu)) + holders +
                takes * word::one_take);
        }

        [[nodiscard]] std::uint32_t k() const
        {
            return parameters.get<std::uint32_t>(polling_workers);
        }

        policies::scheduler_tuning_parameters parameters;
        policies::scheduler_tuning_counters counters;
        std::atomic<std::uint64_t> role{0};
        std::size_t polling_workers =
            policies::scheduler_tuning_parameters::npos;
    };

    void test_part()
    {
        // starts at the pool size (all), its period once attached
        {
            scheduler_state s;
            rule part(std::chrono::milliseconds(10));
            HPX_TEST_EQ(part.period().count(), 0);
            part.attach(s.parameters);
            HPX_TEST_EQ(s.k(), std::uint32_t(num_workers));
            HPX_TEST_EQ(part.period().count(), 10);

            // the first update only reads; then a window of four updates
            // with every holder idle and no takes halves k
            part.update(s.counters, s.parameters);
            s.set_role(8, 0);
            for (int i = 0; i != 3; ++i)
            {
                part.update(s.counters, s.parameters);
                HPX_TEST_EQ(s.k(), std::uint32_t(8));
            }
            part.update(s.counters, s.parameters);
            HPX_TEST_EQ(s.k(), std::uint32_t(4));
        }

        // at k = 1 (load=1), saturated, pulled away more than 4 * 40 times
        // in a window and more idle periods ending: k = 2
        {
            scheduler_state s(1);
            rule part(std::chrono::milliseconds(10));
            part.attach(s.parameters);
            HPX_TEST_EQ(s.k(), std::uint32_t(1));
            part.update(s.counters, s.parameters);
            for (int i = 0; i != 4; ++i)
            {
                s.set_role(1, 50);
                for (int j = 0; j != 60; ++j)
                {
                    s.counters.add_step(0,
                        policies::scheduler_step_counter::spin_found_work, 0);
                }
                part.update(s.counters, s.parameters);
            }
            HPX_TEST_EQ(s.k(), std::uint32_t(2));
        }

        // starts at load=k as configured, at most polling_max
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

        // without the setting (another scheduler) the part has no period
        {
            policies::scheduler_tuning_parameters parameters(2);
            rule part(std::chrono::milliseconds(10));
            part.attach(parameters);
            HPX_TEST_EQ(part.period().count(), 0);
        }

        // without the role word the updates do nothing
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
            HPX_TEST_EQ(
                parameters.get<std::uint32_t>(id), std::uint32_t(num_workers));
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
            // long idle periods on every worker, and a role that is taken
            // less and less often
            for (std::size_t w = 0; w != num_workers; ++w)
            {
                for (int n = 0; n != 4; ++n)
                {
                    s.counters.add_step(
                        w, policies::scheduler_step_counter::woken_up, 9);
                }
            }
            s.set_role(s.k(), i < 20 ? 200 : 0);
            tuner.update(s.counters, s.parameters);
            seen.emplace_back(s.k(), s.parameters.get<float>(0, spin));
        }
        return seen;
    }

    void test_orders()
    {
        auto const seen = run_parts(false);
        HPX_TEST(seen == run_parts(true));
        // the rule lowered k once the takes stopped
        HPX_TEST_LT(seen.back().first, std::uint32_t(num_workers));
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
        HPX_TEST(!fails("polling_period", "20"));
        HPX_TEST(fails("polling_period", "0"));
        HPX_TEST(fails("polling_window", "0"));
        HPX_TEST(fails("polling_window", "four"));
        HPX_TEST(fails("polling_low", "50"));
        HPX_TEST(fails("polling_high", "5"));
        HPX_TEST(fails("polling_max", "-1"));
        HPX_TEST(!fails("polling_max", "2"));

        // the parts of a list
        auto const names = policies::scheduler_tuner_part_names(
            " adaptive-spin,static,,record ");
        HPX_TEST_EQ(names.size(), std::size_t(2));
        HPX_TEST(names.size() == 2 && names[0] == "adaptive-spin" &&
            names[1] == "record");
    }

    ///////////////////////////////////////////////////////////////////////
    // In the tuned scheduler: polling-rule starts k at the pool size, or at
    // load=k, and the scheduler takes it
    std::size_t expected_k = 0;

    int check_k()
    {
        auto const& scheduler =
            *hpx::threads::get_self_id_data()->get_scheduler_base();
        HPX_TEST(
            scheduler.get_polling_workers() == policies::polling_workers::load);
        HPX_TEST_EQ(scheduler.get_polling_workers_count(), expected_k);
        return hpx::local::finalize();
    }

    void run(std::vector<std::string> cfg, std::size_t const k)
    {
        expected_k = k;
        hpx::local::init_params init_args;
        cfg.emplace_back("hpx.os_threads=4");
        cfg.emplace_back("hpx.scheduler_tuner=polling-rule");
        // no decision while the test runs
        cfg.emplace_back("hpx.scheduler_tuner.polling_window=1000000");
        init_args.cfg = std::move(cfg);
        init_args
            .rp_callback = [](hpx::resource::partitioner& rp,
                               hpx::program_options::variables_map const&) {
            rp.create_thread_pool("default",
                hpx::resource::scheduling_policy::local_priority_tuned_fifo);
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

    run({"hpx.polling_workers=all"}, 4);
    run({"hpx.polling_workers=load=2"}, 2);
    run({"hpx.polling_workers=all", "hpx.scheduler_tuner.polling_max=3"}, 3);

    return hpx::util::report_errors();
}
