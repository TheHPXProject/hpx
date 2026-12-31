//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The polling role on a running pool (hpx.polling_workers=load=2): the setting
// reaches the scheduler (two workers hold the role at once), a worker that
// takes the role in an idle step holds it, and the worker hands it on when its
// processing unit is suspended. The release when a worker goes to sleep isn't
// checked: an idle worker may become the sentinel instead and stay awake, and
// it keeps the role then (without a network no worker does background work, so
// the release when a worker starts a busy step isn't exercised either).

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pool_util.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <utility>
#include <vector>

namespace policies = hpx::threads::policies;

namespace {

    policies::scheduler_base& this_scheduler()
    {
        return *hpx::threads::get_self_id_data()->get_scheduler_base();
    }

    // run f on some worker of the pool and wait for it
    template <typename F>
    auto run_on_a_worker(F&& f)
    {
        return hpx::async(std::forward<F>(f)).get();
    }

    // load=2: two workers hold the role at once, a third one doesn't get it
    // (with fewer workers than the test asks for, as many as there are)
    void test_setting_reaches_the_scheduler()
    {
        auto& scheduler = this_scheduler();
        HPX_TEST(
            scheduler.get_polling_workers() == policies::polling_workers::load);
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), std::size_t(0));

        std::size_t const n = hpx::get_num_worker_threads();
        std::size_t const asked = (std::min) (n, std::size_t(3));
        std::size_t const holders = (std::min) (n, std::size_t(2));
        std::ranges::for_each(std::views::iota(std::size_t(0), asked),
            [&](std::size_t const worker) {
                scheduler.set_background_phase(
                    worker, policies::background_phase::idle);
            });
        std::ranges::for_each(std::views::iota(std::size_t(0), asked),
            [&](std::size_t const worker) {
                HPX_TEST_EQ(
                    scheduler.may_poll_network(worker), worker < holders);
            });
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), holders);
        std::ranges::for_each(std::views::iota(std::size_t(0), holders),
            [&](std::size_t const worker) {
                scheduler.release_polling_role(worker);
            });
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), std::size_t(0));

        // one holder from here on
        scheduler.set_polling_workers(policies::polling_workers::load, 1);
    }

    // (needs a second worker: with one, the holder would be this one)
    void test_holder_hands_the_role_on()
    {
        if (hpx::get_num_worker_threads() < 2)
        {
            return;
        }

        auto& scheduler = this_scheduler();
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), std::size_t(0));

        // a thread on another worker than this one takes the role as that
        // worker would in an idle step of its background work (the worker runs
        // this thread, so its scheduling loop doesn't change its phase
        // meanwhile); bound, so that it runs there and not inline here
        std::size_t const here = hpx::get_local_worker_thread_num();
        std::size_t const other = (here + 1) % hpx::get_num_worker_threads();
        hpx::launch::async_policy const on_other(
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(other)));
        std::size_t const holder = hpx::async(on_other, [] {
            auto& s = this_scheduler();
            std::size_t const self = hpx::get_local_worker_thread_num();
            s.set_background_phase(self, policies::background_phase::idle);
            HPX_TEST(s.may_poll_network(self));
            return self;
        }).get();
        HPX_TEST_EQ(holder, other);
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), std::size_t(1));

        // the holder keeps the role while it is awake and idle; it releases
        // it when its processing unit is suspended, and another worker can
        // take it then
        HPX_TEST(scheduler.holds_polling_role(holder));
        auto& pool = hpx::resource::get_thread_pool("default");
        hpx::threads::suspend_processing_unit(pool, holder).get();
        HPX_TEST(!scheduler.holds_polling_role(holder));
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), std::size_t(0));
        scheduler.set_background_phase(here, policies::background_phase::idle);
        HPX_TEST(scheduler.may_poll_network(here));
        HPX_TEST(scheduler.holds_polling_role(here));
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), std::size_t(1));
        HPX_TEST(!scheduler.may_poll_network(holder));
        scheduler.release_polling_role(here);
        hpx::threads::resume_processing_unit(pool, holder).get();

        // with all, every worker may poll
        scheduler.set_polling_workers(policies::polling_workers::all);
        HPX_TEST(scheduler.may_poll_network(holder));
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), std::size_t(0));
        scheduler.set_polling_workers(policies::polling_workers::load);
    }

    void test_fixed_choice()
    {
        auto& scheduler = this_scheduler();
        scheduler.set_polling_workers(policies::polling_workers::fixed, 1);
        HPX_TEST_EQ(scheduler.get_polling_role_holder_count(), std::size_t(0));

        // the first worker may poll, the others may not
        std::vector<hpx::future<void>> checks;
        std::size_t const n = 16 * hpx::get_num_worker_threads();
        checks.reserve(n);
        std::generate_n(std::back_inserter(checks), n, [] {
            return hpx::async([] {
                std::size_t const self = hpx::get_local_worker_thread_num();
                HPX_TEST_EQ(this_scheduler().may_poll_network(self), self == 0);
            });
        });
        hpx::wait_all(checks);

        scheduler.set_polling_workers(policies::polling_workers::all);
        run_on_a_worker([] {
            HPX_TEST(this_scheduler().may_poll_network(
                hpx::get_local_worker_thread_num()));
        });
    }

    int hpx_main()
    {
        test_setting_reaches_the_scheduler();
        test_holder_hands_the_role_on();
        test_fixed_choice();
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.polling_workers=load=2"};
    // suspending a processing unit needs elasticity; without idle backoff,
    // as a worker that goes to sleep releases the role and the test takes and
    // checks it by hand
    init_args.rp_callback = [](auto& rp, auto const&) {
        rp.create_thread_pool("default",
            hpx::resource::scheduling_policy::local_priority_fifo,
            static_cast<policies::scheduler_mode>(
                (policies::scheduler_mode::default_ |
                    policies::scheduler_mode::enable_elasticity) &
                ~policies::scheduler_mode::enable_idle_backoff));
    };
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
