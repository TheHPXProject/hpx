//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// fork_join_executor on a thread pool whose worker threads don't start at
// global worker thread number 0 (--pool-offset creates such a pool, fj_pool).
// The executor has to tell global worker thread numbers (as the resource
// partitioner takes them) from the worker thread numbers within its pool (as
// thread_schedule_hint takes them). A worker thread is identified here by its
// pool and its number within the pool.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <vector>

using hpx::execution::experimental::fork_join_executor;

char const* const pool_name = "fj_pool";
bool use_offset_pool = false;

// run f in a task bound to the given worker thread of pool (its number within
// the pool)
template <typename F>
void run_on(
    hpx::threads::thread_pool_base& pool, std::size_t local_worker, F&& f)
{
    hpx::execution::parallel_executor exec(&pool,
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(
            static_cast<std::int16_t>(local_worker)));

    hpx::async(exec, [&pool, local_worker, &f] {
        HPX_TEST_EQ(hpx::get_thread_pool_num(), pool.get_pool_index());
        HPX_TEST_EQ(hpx::get_local_worker_thread_num(), local_worker);
        f();
    }).get();
}

// the worker threads (number within their pool) the elements of a
// bulk_sync_execute ran on, which must all belong to pool
template <typename Executor>
std::set<std::size_t> run_bulk(Executor& exec, std::size_t size,
    hpx::threads::thread_pool_base const& pool)
{
    std::vector<std::atomic<std::size_t>> workers(size);
    std::vector<int> input(size, 1);
    std::atomic<int> sum{0};
    std::atomic<std::size_t> next{0};

    hpx::parallel::execution::bulk_sync_execute(
        exec,
        [&](int i) {
            sum += i;
            HPX_TEST_EQ(hpx::get_thread_pool_num(), pool.get_pool_index());
            workers[next++] = hpx::get_local_worker_thread_num();
        },
        input);
    HPX_TEST_EQ(sum.load(), static_cast<int>(size));
    HPX_TEST_EQ(next.load(), size);

    std::set<std::size_t> result;
    for (auto const& w : workers)
    {
        result.insert(w.load());
    }
    return result;
}

// the default PU-mask: all elements run on the worker threads of the pool,
// one per PU of the pool
void test_default_mask(hpx::threads::thread_pool_base& pool)
{
    std::cerr << "test_default_mask(" << pool.get_pool_name() << ")\n";

    std::size_t const count = pool.get_os_thread_count();

    run_on(pool, 0, [&] {
        for (auto const sched : {fork_join_executor::loop_schedule::static_,
                 fork_join_executor::loop_schedule::dynamic})
        {
            fork_join_executor exec{hpx::threads::thread_priority::bound,
                hpx::threads::thread_stacksize::small_, sched};

            std::set<std::size_t> const workers = run_bulk(exec, 256, pool);
            for (std::size_t const w : workers)
            {
                HPX_TEST_LT(w, count);
            }
            if (sched == fork_join_executor::loop_schedule::static_)
            {
                // every slot gets a part of the elements
                HPX_TEST_EQ(workers.size(), count);
            }
        }
    });
}

// a PU-mask with the PU of the pool's worker thread 1 only, created from the
// pool's worker thread caller_worker: the elements run on that worker
// thread, whether the caller takes the slot (caller_worker == 1) or waits
void test_single_pu_mask(hpx::threads::thread_pool_base& pool,
    std::size_t caller_worker, hpx::threads::thread_stacksize stacksize)
{
    std::cerr << "test_single_pu_mask(" << pool.get_pool_name()
              << ", caller_worker = " << caller_worker << ")\n";

    // the resource partitioner takes the global worker thread number
    auto const& rp = hpx::resource::get_partitioner();
    hpx::threads::mask_type pu_mask(hpx::threads::hardware_concurrency());
    hpx::threads::set(pu_mask, rp.get_pu_num(pool.get_thread_offset() + 1));

    run_on(pool, caller_worker, [&] {
        for (auto const sched : {fork_join_executor::loop_schedule::static_,
                 fork_join_executor::loop_schedule::dynamic})
        {
            fork_join_executor exec{pu_mask,
                hpx::threads::thread_priority::bound, stacksize, sched};

            std::set<std::size_t> const workers = run_bulk(exec, 32, pool);
            HPX_TEST_EQ(workers.size(), std::size_t(1));
            HPX_TEST_EQ(*workers.begin(), std::size_t(1));
        }
    });
}

int hpx_main()
{
    hpx::threads::thread_pool_base& pool =
        hpx::resource::get_thread_pool(use_offset_pool ? pool_name : "default");
    if (use_offset_pool)
    {
        HPX_TEST_LT(std::size_t(0), pool.get_thread_offset());
    }

    test_default_mask(pool);

    if (pool.get_os_thread_count() >= 2)
    {
        for (auto const stacksize : {hpx::threads::thread_stacksize::small_,
                 hpx::threads::thread_stacksize::nostack})
        {
            test_single_pu_mask(pool, 1, stacksize);
            test_single_pu_mask(pool, 0, stacksize);
        }
    }

    return hpx::local::finalize();
}

// fj_pool takes the second half of the processing units
void init_pools(
    hpx::resource::partitioner& rp, hpx::program_options::variables_map const&)
{
    std::size_t const requested = rp.get_number_requested_threads();
    if (requested < 4)
    {
        // too few worker threads for two pools of at least two each
        use_offset_pool = false;
        return;
    }

    // collect the PUs of fj_pool before creating it: on a machine with fewer
    // PUs than requested threads there may be too few of them, and an empty
    // pool would make the runtime fail when it sets up the pools
    std::vector<hpx::resource::pu const*> pool_pus;
    std::size_t n = 0;
    for (hpx::resource::numa_domain const& d : rp.numa_domains())
    {
        for (hpx::resource::core const& c : d.cores())
        {
            for (hpx::resource::pu const& p : c.pus())
            {
                if (n >= requested / 2 && n < requested)
                {
                    pool_pus.push_back(&p);
                }
                ++n;
            }
        }
    }

    if (pool_pus.size() < 2)
    {
        // too few PUs for a second pool of at least two worker threads
        use_offset_pool = false;
        return;
    }

    rp.create_thread_pool(pool_name);
    for (hpx::resource::pu const* p : pool_pus)
    {
        rp.add_resource(*p, pool_name);
    }
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc(
        "usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("pool-offset",
        "run on a second thread pool (fj_pool) that doesn't start at worker "
        "thread 0");

    for (int i = 1; i != argc; ++i)
    {
        if (std::strcmp(argv[i], "--pool-offset") == 0)
        {
            use_offset_pool = true;
        }
    }

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc;
    if (use_offset_pool)
    {
        init_args.rp_callback = &init_pools;
    }

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
