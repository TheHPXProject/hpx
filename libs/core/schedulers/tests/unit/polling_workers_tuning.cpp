//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The local-priority-tuned-fifo scheduler makes hpx.polling_workers a tunable
// setting: 0 for all workers, k for load=k. It starts with the configured
// value, and the scheduler takes the setting whenever a tuner changes it, in
// its attach or in an update. A choice the setting can't express (a fixed
// number of workers) stays until a tuner changes the setting.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace policies = hpx::threads::policies;
using policies::polling_workers;

namespace {

    constexpr std::chrono::milliseconds period(5);
    constexpr std::chrono::seconds timeout(10);
    constexpr std::uint32_t untouched = static_cast<std::uint32_t>(-1);

    int argc_ = 0;
    char** argv_ = nullptr;

    // the value of the setting the tuner saw in its attach
    std::atomic<std::uint32_t> attached_value{untouched};

    // the value the tuner sets in its attach, and in its updates (untouched:
    // none)
    std::atomic<std::uint32_t> attach_value{untouched};
    std::atomic<std::uint32_t> update_value{untouched};

    std::atomic<std::size_t> updates{0};

    struct polling_tuner final : policies::scheduler_tuner_part
    {
        [[nodiscard]] std::string_view name() const noexcept override
        {
            return "polling";
        }

        [[nodiscard]] std::span<std::string_view const> settings()
            const noexcept override
        {
            static constexpr std::string_view names[] = {"hpx.polling_workers"};
            return names;
        }

        void attach(policies::scheduler_tuning_parameters& parameters) override
        {
            id = parameters.find("hpx.polling_workers");
            HPX_TEST(id != policies::scheduler_tuning_parameters::npos);
            attached_value = parameters.get<std::uint32_t>(id);
            if (std::uint32_t const value = attach_value; value != untouched)
            {
                parameters.set_all(id, value);
            }
        }

        [[nodiscard]] std::chrono::milliseconds period() const override
        {
            return ::period;
        }

        void update(policies::scheduler_tuning_counters const&,
            policies::scheduler_tuning_parameters& parameters) override
        {
            if (std::uint32_t const value = update_value; value != untouched)
            {
                parameters.set_all(id, value);
            }
            ++updates;
        }

        std::size_t id = policies::scheduler_tuning_parameters::npos;
    };

    policies::scheduler_base& this_scheduler()
    {
        return *hpx::threads::get_self_id_data()->get_scheduler_base();
    }

    // let the tuner set the given value in its updates, and wait until the
    // scheduler has taken it (two more updates)
    void set_by_update(std::uint32_t const value)
    {
        update_value = value;
        std::size_t const until = updates.load() + 2;
        auto const deadline = std::chrono::steady_clock::now() + timeout;
        while (updates.load() < until &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::sleep_for(period);
        }
        HPX_TEST_LTE(until, updates.load());
    }

    void test_choice(polling_workers const choice, std::size_t const count)
    {
        auto const& scheduler = this_scheduler();
        HPX_TEST(scheduler.get_polling_workers() == choice);
        HPX_TEST_EQ(scheduler.get_polling_workers_count(), count);
    }

    // run hpx_main with the given configuration on the tuned scheduler with
    // the tuner above
    void run(int (*hpx_main)(), std::vector<std::string> cfg)
    {
        attached_value = untouched;
        update_value = untouched;
        updates = 0;

        hpx::local::init_params init_args;
        cfg.emplace_back("hpx.os_threads=4");
        cfg.emplace_back("hpx.scheduler_tuner=polling");
        init_args.cfg = HPX_MOVE(cfg);
        // the pool has background work of its own, so that all its workers
        // do background work and may hold the role (the local runtime has
        // no network's)
        init_args.rp_callback =
            [](hpx::resource::partitioner& rp,
                hpx::program_options::variables_map const&) {
                rp.create_thread_pool("default",
                    hpx::resource::scheduling_policy::local_priority_tuned_fifo,
                    hpx::threads::policies::scheduler_mode::default_,
                    [](std::size_t) { return false; });
            };
        HPX_TEST_EQ(hpx::local::init(hpx_main, argc_, argv_, init_args), 0);
    }

    // load=2 starts the setting at 2; the tuner moves it to all and back to
    // load with 3 holders; both at most as many as there are workers (the
    // tests may run on fewer than they ask for)
    int test_load()
    {
        std::size_t const two =
            (std::min) (std::size_t(2), hpx::get_os_thread_count());
        HPX_TEST_EQ(attached_value.load(), static_cast<std::uint32_t>(two));
        test_choice(polling_workers::load, two);

        set_by_update(0);
        test_choice(polling_workers::all, 0);

        set_by_update(3);
        test_choice(polling_workers::load,
            (std::min) (std::size_t(3), hpx::get_os_thread_count()));

        return hpx::local::finalize();
    }

    // a fixed number of workers starts the setting at 0 (all) but stays
    // while the setting does, until the tuner changes it
    int test_fixed()
    {
        HPX_TEST_EQ(attached_value.load(), std::uint32_t(0));
        test_choice(polling_workers::fixed, 1);

        set_by_update(0);
        test_choice(polling_workers::fixed, 1);

        set_by_update(2);
        test_choice(polling_workers::load,
            (std::min) (std::size_t(2), hpx::get_os_thread_count()));

        return hpx::local::finalize();
    }

    // the scheduler takes a value the tuner sets in its attach before the
    // workers start
    int test_attach()
    {
        HPX_TEST_EQ(attached_value.load(), std::uint32_t(0));
        test_choice(polling_workers::load, 1);
        return hpx::local::finalize();
    }

    // the setting goes up to the number of workers that do background work
    // (all of them here): a configured load=k with more holders starts the
    // setting and the role there
    int test_more_than_workers()
    {
        HPX_TEST_EQ(attached_value.load(),
            static_cast<std::uint32_t>(hpx::get_os_thread_count()));
        test_choice(polling_workers::load, hpx::get_os_thread_count());
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    argc_ = argc;
    argv_ = argv;

    policies::register_scheduler_tuner_part(
        "polling", [](policies::scheduler_tuner_context const&) {
            return std::make_unique<polling_tuner>();
        });

    run(test_load, {"hpx.polling_workers=load=2"});
    run(test_fixed, {"hpx.polling_workers=1"});

    attach_value = 1;
    run(test_attach, {"hpx.polling_workers=all"});
    attach_value = untouched;

    run(test_more_than_workers, {"hpx.polling_workers=load=100"});

    return hpx::util::report_errors();
}
