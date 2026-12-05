//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An idle worker of the work-requesting scheduler has to see the tasks and the
// steal requests waiting in its channels, and the work other workers would
// send to it, but not the work it can't get (see has_work_for).
//
// The test drives the workers of a scheduler that is not run by any pool, so
// that it knows what is in the queues and channels at any time. The threads it
// creates belong to the scheduler that runs the test, which runs them in the
// end.

#include <hpx/init.hpp>
#include <hpx/modules/affinity.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace policies = hpx::threads::policies;
using hpx::threads::thread_id_ref_type;
using hpx::threads::thread_priority;

using scheduler_type = policies::local_workrequesting_scheduler<>;

constexpr std::size_t num_workers = 2;

struct tester
{
    explicit tester(scheduler_type& sched)
      : sched_(sched)
      , runner_(hpx::threads::get_self_id_data()->get_scheduler_base())
    {
        sched_.set_parent_pool(&hpx::resource::get_thread_pool("default"));

        // this changes thread local data, don't do that on a worker thread
        std::thread([this] {
            for (std::size_t i = 0; i != num_workers; ++i)
                sched_.on_start_thread(i);
        }).join();
    }

    ~tester()
    {
        // wait for all threads created here
        hpx::util::yield_while(
            [this] { return finished_.load() != num_created_; });
    }

    tester(tester const&) = delete;
    tester& operator=(tester const&) = delete;

    void create(std::size_t worker, std::size_t count,
        thread_priority priority = thread_priority::normal, bool staged = false)
    {
        for (std::size_t i = 0; i != count; ++i)
        {
            hpx::threads::thread_init_data data(
                hpx::threads::make_thread_function_nullary(
                    [this] { ++finished_; }),
                "workrequesting_has_work_for", priority,
                hpx::threads::thread_schedule_hint(
                    static_cast<std::int16_t>(worker)),
                hpx::threads::thread_stacksize::small_,
                hpx::threads::thread_schedule_state::pending, !staged, runner_);

            thread_id_ref_type id;
            sched_.create_thread(data, staged ? nullptr : &id, hpx::throws);
            ++num_created_;
        }
    }

    // one idle round of a worker, it sends a steal request only if it may steal
    void idle_round(std::size_t worker, bool may_steal)
    {
        std::int64_t idle_loop_count = 0;
        std::size_t added = 0;
        thread_id_ref_type next;
        sched_.wait_or_add_new(
            worker, true, idle_loop_count, may_steal, added, &next);
        if (next)
            run(HPX_MOVE(next));
    }

    // the worker takes one thread (after answering steal requests)
    bool run_next(std::size_t worker, bool may_steal)
    {
        thread_id_ref_type thrd;
        if (!sched_.get_next_thread(worker, true, thrd, may_steal))
            return false;
        run(HPX_MOVE(thrd));
        return true;
    }

    // the worker takes all threads it has
    void drain(std::size_t worker)
    {
        do
        {
            while (run_next(worker, false))
            {
            }
            if (sched_.get_queue_length(worker) != 0)
                idle_round(worker, false);
        } while (sched_.get_queue_length(worker) != 0);
    }

    void run(thread_id_ref_type&& thrd)
    {
        runner_->schedule_thread(
            HPX_MOVE(thrd), hpx::threads::thread_schedule_hint(), true);
    }

    bool has_work(std::size_t worker, bool may_steal) const
    {
        return sched_.has_work_for(worker, may_steal);
    }

    void check_idle() const
    {
        for (std::size_t i = 0; i != num_workers; ++i)
        {
            HPX_TEST_EQ(sched_.get_queue_length(i), std::int64_t(0));
            HPX_TEST(!has_work(i, false));
            HPX_TEST(!has_work(i, true));
        }
    }

    scheduler_type& sched_;
    policies::scheduler_base* runner_;
    std::atomic<std::size_t> finished_{0};
    std::size_t num_created_ = 0;
};

void test_requests(tester& t)
{
    t.check_idle();

    // worker 0 asks worker 1 for work
    t.idle_round(0, true);
    HPX_TEST_EQ(t.sched_.get_queue_length(1), std::int64_t(0));
    HPX_TEST(t.has_work(1, false));
    HPX_TEST(t.has_work(1, true));
    HPX_TEST(!t.has_work(0, true));

    // worker 1 has nothing and returns the request
    t.idle_round(1, false);
    HPX_TEST(!t.has_work(1, true));
    HPX_TEST_EQ(t.sched_.get_queue_length(0), std::int64_t(0));
    HPX_TEST(t.has_work(0, false));

    // worker 0 drops it
    t.idle_round(0, false);
    t.check_idle();
}

void test_tasks(tester& t)
{
    t.check_idle();

    // worker 0 asks worker 1, which runs one thread and sends half of the rest
    t.create(1, 5);
    HPX_TEST(t.has_work(1, false));
    HPX_TEST(t.has_work(0, true));
    HPX_TEST(!t.has_work(0, false));

    t.idle_round(0, true);
    HPX_TEST(t.run_next(1, true));
    HPX_TEST_EQ(t.sched_.get_queue_length(1), std::int64_t(2));
    t.drain(1);

    // nothing is queued anywhere, the tasks are in the channel of worker 0
    HPX_TEST_EQ(t.sched_.get_queue_length(0), std::int64_t(0));
    HPX_TEST_EQ(t.sched_.get_queue_length(1), std::int64_t(0));
    HPX_TEST(t.has_work(0, false));
    HPX_TEST(t.has_work(0, true));
    HPX_TEST(!t.has_work(1, true));

    t.idle_round(0, false);
    t.drain(0);
    t.check_idle();
}

// does worker 0 see the given threads of worker 1?
void test_victim(tester& t, std::size_t count, thread_priority priority,
    bool staged, bool expected)
{
    t.check_idle();
    t.create(1, count, priority, staged);
    HPX_TEST(t.has_work(1, false));
    HPX_TEST(!t.has_work(0, false));
    HPX_TEST_EQ(t.has_work(0, true), expected);
    t.drain(1);
    t.check_idle();
}

void test_default_minima(tester& t)
{
    test_requests(t);
    test_tasks(t);

    // workers steal half of the pending threads, which is none of a single one
    test_victim(t, 1, thread_priority::normal, false, false);
    test_victim(t, 2, thread_priority::normal, false, true);
}

// at least 3 pending threads or 4 staged tasks
void test_minima(tester& t)
{
    test_victim(t, 2, thread_priority::normal, false, false);
    test_victim(t, 3, thread_priority::normal, false, true);
    test_victim(t, 2, thread_priority::high, false, false);
    test_victim(t, 3, thread_priority::high, false, true);
    test_victim(t, 3, thread_priority::normal, true, false);
    test_victim(t, 4, thread_priority::normal, true, true);

    // these are never sent to other workers
    test_victim(t, 10, thread_priority::bound, false, false);
    test_victim(t, 10, thread_priority::low, false, false);

    // a victim with too few pending threads converts its staged tasks
    t.create(1, 1);
    t.create(1, 3, thread_priority::normal, true);
    HPX_TEST(!t.has_work(0, true));
    t.create(1, 1, thread_priority::normal, true);
    HPX_TEST(t.has_work(0, true));
    t.drain(1);
    t.check_idle();
}

int main(int, char* argv[])
{
    // worker threads on the same PU are always in the same NUMA domain
    policies::detail::affinity_data affinity;
    affinity.set_pu_nums(std::vector<std::size_t>(num_workers, 0));

    // the schedulers have to outlive the threads created in their queues
    policies::thread_queue_init_parameters const defaults(
        HPX_THREAD_QUEUE_MAX_THREAD_COUNT, 0, 0);
    scheduler_type default_minima(
        {num_workers, affinity, num_workers, defaults}, false);

    policies::thread_queue_init_parameters const parameters(
        HPX_THREAD_QUEUE_MAX_THREAD_COUNT, 3, 4);
    scheduler_type minima(
        {num_workers, affinity, num_workers, parameters}, false);

    std::string const queuing = "--hpx:queuing=local-workrequesting-fifo";
    std::vector<char*> av = {argv[0], const_cast<char*>(queuing.c_str())};

    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=1"};

    HPX_TEST_EQ(hpx::local::init(
                    [&](int, char**) {
                        {
                            tester t(default_minima);
                            test_default_minima(t);
                        }
                        {
                            tester t(minima);
                            test_minima(t);
                        }
                        return hpx::local::finalize();
                    },
                    static_cast<int>(av.size()), av.data(), init_args),
        0);

    return hpx::util::report_errors();
}
