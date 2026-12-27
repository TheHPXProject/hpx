//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A negative test: two HPX threads on two worker threads access a plain int
// without synchronization. With the fiber annotations in place ThreadSanitizer
// sees the two fibers and has to report the race, which makes the process exit
// with a non-zero code. The test is registered with a regular expression that
// matches the report of this file only, and only for ThreadSanitizer builds.
//
// Note that races between HPX threads that only ever run on the same worker
// thread are not reported, because the switches use __tsan_switch_to_fiber
// with flags 0 (see issue #8499). The pairs below therefore record the worker
// thread each of them started on, and the test fails when no pair ever ran on
// two different worker threads: without that it would silently stop testing
// anything on a machine that keeps both threads on one worker.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>

#include <atomic>
#include <cstddef>

namespace {

    int counter = 0;    // plain int, accessed without synchronization

    void touch_counter()
    {
        ++counter;
    }
}    // namespace

int hpx_main()
{
    // Only a pair that runs on two worker threads tests the annotations: two
    // HPX threads that take turns on one worker thread are ordered by the
    // annotated switches and are not reported (see issue #8499). Count the
    // iterations that did run on two different worker threads, so that the
    // test cannot pass by luck.
    std::size_t distinct_workers = 0;

    for (std::size_t i = 0; i != 200; ++i)
    {
        std::atomic<std::size_t> worker1{static_cast<std::size_t>(-1)};
        std::atomic<std::size_t> worker2{static_cast<std::size_t>(-1)};

        // both HPX threads are started before the first one runs, so they are
        // picked up by the two worker threads and the accesses below race
        auto f1 = hpx::async([&]() {
            worker1.store(
                hpx::get_worker_thread_num(), std::memory_order_relaxed);
            touch_counter();
            hpx::this_thread::yield();
            touch_counter();
        });
        auto f2 = hpx::async([&]() {
            worker2.store(
                hpx::get_worker_thread_num(), std::memory_order_relaxed);
            touch_counter();
            hpx::this_thread::yield();
            touch_counter();
        });

        f1.get();
        f2.get();

        if (worker1.load(std::memory_order_relaxed) !=
            worker2.load(std::memory_order_relaxed))
        {
            ++distinct_workers;
        }
    }

    // With halt_on_error=1 ThreadSanitizer ends the process as soon as it
    // reports the accesses above, so this line is only reached when they were
    // not reported at all.
    int const result = hpx::local::finalize();
    return distinct_workers == 0 ? 1 : result;
}

int main(int argc, char* argv[])
{
    // hpx::local::init returns what hpx_main returned. The exit code matters
    // here: 1 without a ThreadSanitizer report means the two HPX threads never
    // ran on two worker threads, i.e. the test did not test anything.
    return hpx::local::init(hpx_main, argc, argv);
}
