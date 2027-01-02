//  Copyright (c) 2026 Anurag Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An idle worker with background work (a parcelport poller) must not spin
// through the backoff as the sentinel without running the background work:
// it returns to the scheduling loop as the sentinel instead, so the background
// work keeps polling while the worker is idle. The backoff periods it stays
// awake through are counted for a tuner, and the period that ends when the
// worker finds work is counted in the step its idle time ends in.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF) &&                           \
    defined(HPX_HAVE_NETWORKING)

namespace {

    std::atomic<std::size_t> background_calls{0};
    std::atomic<hpx::threads::policies::scheduler_base*> scheduler_ptr{nullptr};
    std::atomic<std::uint32_t> max_idle_backoff_count{0};

    bool count_background_work(std::size_t worker)
    {
        background_calls.fetch_add(1, std::memory_order_relaxed);
        if (auto* scheduler = scheduler_ptr.load(std::memory_order_relaxed))
        {
            std::uint32_t const count = scheduler->idle_backoff_count(worker);
            std::uint32_t seen =
                max_idle_backoff_count.load(std::memory_order_relaxed);
            while (seen < count &&
                !max_idle_backoff_count.compare_exchange_weak(
                    seen, count, std::memory_order_relaxed))
            {
            }
        }
        return false;
    }

    // what the scheduler counted for its tuner
    std::atomic<std::uint32_t> sentinel_periods{0};
    std::atomic<std::uint32_t> sentinel_found_work{0};
    std::atomic<std::uint32_t> long_sentinel_periods{0};

    // changes nothing, only reads the counters
    struct reading_tuner final : hpx::threads::policies::scheduler_tuner_part
    {
        [[nodiscard]] std::string_view name() const noexcept override
        {
            return "reading";
        }

        [[nodiscard]] std::span<std::string_view const> settings()
            const noexcept override
        {
            return {};
        }

        [[nodiscard]] std::chrono::milliseconds period() const override
        {
            return std::chrono::milliseconds(5);
        }

        void update(
            hpx::threads::policies::scheduler_tuning_counters const& counters,
            hpx::threads::policies::scheduler_tuning_parameters&) override
        {
            using namespace hpx::threads::policies;

            std::uint32_t found = 0;
            for (std::size_t i = 0; i != scheduler_tuning_counters::steps; ++i)
            {
                found += counters.get_step(
                    0, scheduler_step_counter::sentinel_found_work, i);
            }
            long_sentinel_periods = counters.get_step(0,
                scheduler_step_counter::sentinel_found_work,
                scheduler_tuning_counters::steps - 1);
            sentinel_periods =
                counters.get(0, scheduler_counter::idle_sentinel);
            sentinel_found_work = found;
        }
    };
}    // namespace

// The only worker is idle while this thread is suspended, as the sentinel that
// polls its background work. The periods it stays awake through are counted as
// they complete, and the idle period ends in the last step when it is longer
// than all backoff steps together.
int tuned_main()
{
    auto* scheduler = hpx::threads::get_self_id_data()->get_scheduler_base();
    std::size_t const worker = hpx::get_worker_thread_num();

    // New work resets the backoff of a polling sentinel. A spin step after that
    // is counted as a spin, so the sentinel's time has to start over. These
    // rules count for themselves, not for the tuner of the pool.
    using namespace hpx::threads::policies;
    tuned_scheduling_rules rules(worker + 1);
    rules.register_parameters(
        thread_queue_init_parameters(), scheduling_policy_init_parameters());
    auto const poll_as_sentinel = [&] {
        for (int i = 0; i != 100 &&
            !scheduler->polling_sentinel_idle_time(worker).has_value();
            ++i)
        {
            HPX_TEST(scheduler->idle_callback_with_rules(worker, rules));
        }
        return scheduler->polling_sentinel_idle_time(worker).has_value();
    };
    scheduler->reset_idle_backoff(worker);
    HPX_TEST(poll_as_sentinel());
    scheduler->do_some_work(worker);
    HPX_TEST(scheduler->idle_callback_with_rules(worker, rules));
    HPX_TEST(!scheduler->polling_sentinel_idle_time(worker).has_value());
    HPX_TEST(poll_as_sentinel());
    scheduler->reset_idle_backoff(worker);
    HPX_TEST(!scheduler->polling_sentinel_idle_time(worker).has_value());

    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (long_sentinel_periods.load() == 0 &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::suspend(std::chrono::milliseconds(10));
    }
    HPX_TEST_LT(std::uint32_t(0), long_sentinel_periods.load());
    // The long idle before the work arrived took several backoff periods,
    // which were counted before the one in which the work was found.
    HPX_TEST_LT(sentinel_found_work.load(), sentinel_periods.load());

    return hpx::local::finalize();
}

int hpx_main()
{
    auto* scheduler = hpx::threads::get_self_id_data()->get_scheduler_base();
    std::size_t const worker = hpx::get_worker_thread_num();

    // the scheduling loop records that this worker runs background work
    HPX_TEST(scheduler->has_background_work(worker));

    // Each idle callback succeeds and takes one backoff step, also those past
    // the spin steps, and finding work resets the count. Whether the worker
    // returns to its scheduling loop in between is checked below.
    scheduler->reset_idle_backoff(worker);
    for (std::uint32_t count = 1; count != 19; ++count)
    {
        HPX_TEST(scheduler->idle_callback(worker));
        HPX_TEST_EQ(scheduler->idle_backoff_count(worker), count);
    }
    scheduler->reset_idle_backoff(worker);
    HPX_TEST_EQ(scheduler->idle_backoff_count(worker), std::uint32_t(0));

    // While the worker is idle, its scheduling loop keeps running empty
    // rounds and calls the background work in them. The background callback
    // records the largest backoff step the worker reached. If the sentinel
    // spun through the backoff periods instead of returning to the loop, the
    // count would advance only a few times (the last period is 100 ms). Wait
    // until the observed count advances instead of relying on a fixed
    // suspension, with a bounded failure timeout generous for loaded runners.
    // Each suspension is longer than the last, as the count starts over when
    // this thread resumes: a slow worker gets enough time for the steps.
    scheduler_ptr.store(scheduler, std::memory_order_relaxed);
    std::size_t const before = background_calls.load();
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(20);
    std::chrono::milliseconds idle(1);
    while (max_idle_backoff_count.load(std::memory_order_relaxed) <= 100 &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::suspend(idle);
        idle *= 2;
    }
    std::size_t const after = background_calls.load();
    scheduler_ptr.store(nullptr, std::memory_order_relaxed);
    HPX_TEST_LT(std::uint32_t(100),
        max_idle_backoff_count.load(std::memory_order_relaxed));
    HPX_TEST_LT(std::size_t(10), after - before);

    return hpx::local::finalize();
}

#else

int hpx_main()
{
    return hpx::local::finalize();
}

#endif

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=1", "hpx.max_idle_loop_count=10",
        "hpx.max_idle_backoff_time=100000"};
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF) &&                           \
    defined(HPX_HAVE_NETWORKING)
    hpx::threads::policies::register_scheduler_tuner_part(
        "reading", [](hpx::threads::policies::scheduler_tuner_context const&) {
            return std::make_unique<reading_tuner>();
        });
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default",
            hpx::resource::scheduling_policy::local_priority_fifo,
            hpx::threads::policies::scheduler_mode::default_,
            count_background_work);
    };
#endif

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF) &&                           \
    defined(HPX_HAVE_NETWORKING)
    init_args.cfg.emplace_back("hpx.scheduler_tuner=reading");
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default",
            hpx::resource::scheduling_policy::local_priority_tuned_fifo,
            hpx::threads::policies::scheduler_mode::default_,
            count_background_work);
    };
    HPX_TEST_EQ(hpx::local::init(tuned_main, argc, argv, init_args), 0);
#endif
    return hpx::util::report_errors();
}
