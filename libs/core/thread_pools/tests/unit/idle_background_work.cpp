//  Copyright (c) 2026 Anurag Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An idle worker with background work (a parcelport poller) must not spin
// through the idle backoff without running the background work: it returns to
// the scheduling loop instead, so the background work keeps polling while the
// worker is idle.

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

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)

namespace {

    std::atomic<std::size_t> background_calls{0};

    bool count_background_work(std::size_t)
    {
        background_calls.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
}    // namespace

int hpx_main()
{
    auto* scheduler =
        hpx::threads::get_self_id_data()->get_scheduler_base();
    std::size_t const worker = hpx::get_worker_thread_num();

    // the scheduling loop records that this worker runs background work
    HPX_TEST(scheduler->has_background_work(worker));

    // An idle callback with background work returns to the scheduling loop
    // without spinning through the backoff steps. Without it, the steps up to
    // the 100 ms maximum would take more than 200 ms.
    scheduler->reset_idle_backoff(worker);
    auto const start = std::chrono::steady_clock::now();
    for (int i = 0; i != 18; ++i)
    {
        HPX_TEST(scheduler->idle_callback(worker));
    }
    auto const elapsed = std::chrono::steady_clock::now() - start;
    HPX_TEST(elapsed < std::chrono::milliseconds(10));
    scheduler->reset_idle_backoff(worker);

    // while the worker is idle, the background work is run in its empty
    // scheduling loop rounds instead of being skipped for a backoff period
    std::size_t const before = background_calls.load();
    hpx::this_thread::suspend(std::chrono::milliseconds(300));
    std::size_t const after = background_calls.load();
    HPX_TEST(after - before > std::size_t(1000));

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
