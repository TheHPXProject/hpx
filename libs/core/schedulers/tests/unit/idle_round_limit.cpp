//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// In fast idle mode a worker takes each backoff step after empty rounds of its
// scheduling loop that last about as long as the step: once it has measured
// the rate of its rounds over a run of them between two steps, far fewer
// rounds than the max_idle_loop_count / (1 + max_idle_loop_count / 1024) it
// ran before every step until then. In normal mode the limit stays
// max_idle_loop_count.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>

using hpx::threads::policies::scheduler_base;
using hpx::threads::policies::scheduler_mode;

int hpx_main()
{
    scheduler_base* scheduler =
        hpx::threads::get_self_id_data()->get_scheduler_base();
    std::int64_t const max = scheduler->get_max_idle_loop_count();
    std::int64_t const cap = scheduler_base::fast_idle_round_cap(max);

    // normal mode: max_idle_loop_count before every step
    std::size_t const worker = hpx::get_worker_thread_num();
    HPX_TEST_EQ(scheduler->idle_round_limit(worker, max), max);

    // the progress towards the thresholds derived from max_idle_loop_count:
    // the rounds in normal mode
    HPX_TEST_EQ(scheduler->idle_loop_progress(worker, 10), std::int64_t(10));

    // fast idle mode: the old limit until the worker has measured its rate
    hpx::threads::add_scheduler_mode(scheduler_mode::fast_idle_mode);

    // and the rounds scaled as before until the worker backs off (this one
    // has work, so it hasn't)
    HPX_TEST_EQ(scheduler->idle_loop_progress(hpx::get_worker_thread_num(), 10),
        10 * (1 + max / 1024));
    HPX_TEST_LTE(
        scheduler->idle_round_limit(hpx::get_worker_thread_num(), max), cap);

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    // Let the workers idle through their first steps (the first six are
    // spun with the default spin time of 50 us); a worker found work since,
    // so its next step is the first one, of 1 us, which takes about as many
    // rounds as a microsecond holds
    for (int i = 0; i != 10; ++i)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    HPX_TEST_LT(
        scheduler->idle_round_limit(hpx::get_worker_thread_num(), max), cap);
#endif

    hpx::threads::remove_scheduler_mode(scheduler_mode::fast_idle_mode);
    return hpx::local::finalize();
}

int main(int, char* argv[])
{
    // a scheduler that starts in normal mode, whatever the command line the
    // tests are run with chooses (local-workrequesting-fifo always runs in
    // fast idle mode)
    char* args[] = {argv[0], nullptr};
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=2", "hpx.scheduler=local-priority-fifo"};
    HPX_TEST_EQ(hpx::local::init(hpx_main, 1, args, init_args), 0);
    return hpx::util::report_errors();
}
