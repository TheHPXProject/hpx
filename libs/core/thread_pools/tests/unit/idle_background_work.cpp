//  Copyright (c) 2026 Anurag Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An idle worker with background work (a parcelport poller) must not spin
// through the backoff as the sentinel without running the background work:
// it returns to the scheduling loop as the sentinel instead, so the background
// work keeps polling while the worker is idle.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)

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
}    // namespace

int hpx_main()
{
    auto* scheduler = hpx::threads::get_self_id_data()->get_scheduler_base();
    std::size_t const worker = hpx::get_worker_thread_num();

    // the scheduling loop records that this worker runs background work
    HPX_TEST(scheduler->has_background_work(worker));

    // A worker with background work returns to the scheduling loop as the
    // sentinel across idle callbacks. No wall-clock limit is checked here.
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
    scheduler_ptr.store(scheduler, std::memory_order_relaxed);
    std::size_t const before = background_calls.load();
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (max_idle_backoff_count.load(std::memory_order_relaxed) <= 100 &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::suspend(std::chrono::milliseconds(1));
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
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default",
            hpx::resource::scheduling_policy::local_priority_fifo,
            hpx::threads::policies::scheduler_mode::default_,
            count_background_work);
    };
#endif

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
