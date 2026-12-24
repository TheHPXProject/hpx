//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx.stacks.unbind_on_reset=3: a thread that went below the resident part of
// its stack leaves the stack marked as dirty when it ends, and an idle worker
// releases the dirty stacks of its pooled thread objects. The test runs with
// each scheduler (see CMakeLists.txt): rounds of threads that write deep into
// their stacks, each followed by an idle phase. Every thread has to see its
// own writes, also on stacks released before. On Linux, the idle workers have
// to release stacks after each round: the stacks' pages advised with
// MADV_FREE show up as LazyFree in /proc/self/smaps_rollup. (The coroutine
// counters can't be used here: the test links HPX as a shared library and
// would read a copy of its own.)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/hardware.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <fstream>
#include <string>
#include <vector>

#if defined(__linux) || defined(linux) || defined(__linux__)
#include <sys/mman.h>
#endif

namespace {

    constexpr std::size_t threads_per_round = 64;
    constexpr std::size_t rounds = 3;

    // the (small) stack size of the threads of a round, as they see it
    std::atomic<std::size_t> task_stack_size{0};

    // Write 2 KB of stack per level and check it after the recursive call,
    // which keeps the compiler from reusing one frame. Returns whether all
    // writes were seen.
    HPX_NOINLINE bool write_stack(unsigned int levels)
    {
        unsigned char volatile data[2048];
        for (std::size_t i = 0; i != sizeof(data); ++i)
            data[i] = static_cast<unsigned char>(levels + i);

        bool ok = levels == 0 || write_stack(levels - 1);
        for (std::size_t i = 0; i != sizeof(data); ++i)
            ok = ok && data[i] == static_cast<unsigned char>(levels + i);
        return ok;
    }

    // Run threads_per_round threads at once, each writing about half of its
    // (small) stack, far below the resident part (one page by default).
    // launch::task makes each one a thread of its own, with its own stack;
    // the latch keeps all of them alive at the same time, so that they need
    // different stacks.
    void deep_round()
    {
        hpx::latch all_started(
            static_cast<std::ptrdiff_t>(threads_per_round + 1));
        std::vector<hpx::future<bool>> results;
        results.reserve(threads_per_round);
        for (std::size_t i = 0; i != threads_per_round; ++i)
        {
            results.push_back(hpx::async(hpx::launch::task, [&all_started] {
                all_started.arrive_and_wait();

                // half of this thread's own stack, at least two pages
                std::size_t const page = hpx::util::hardware::page_size();
                auto const stack_size = static_cast<std::size_t>(
                    hpx::threads::get_stack_size(hpx::threads::get_self_id()));
                task_stack_size.store(stack_size, std::memory_order_relaxed);
                return write_stack(static_cast<unsigned int>(
                    (std::max) (stack_size / 2, 2 * page) / 2048));
            }));
        }
        all_started.arrive_and_wait();

        for (auto& r : results)
            HPX_TEST(r.get());
    }

#if (defined(__linux) || defined(linux) || defined(__linux__)) &&              \
    defined(HPX_HAVE_THREAD_STACK_MMAP) &&                                     \
    !defined(HPX_HAVE_ADDRESS_SANITIZER) && defined(MADV_FREE)
#define HPX_TEST_LAZYFREE

    // The process's memory advised with MADV_FREE and not reclaimed yet, in
    // KB, or -1 where the kernel doesn't report it (before Linux 4.14).
    long lazyfree_kb()
    {
        std::ifstream in("/proc/self/smaps_rollup");
        std::string key;
        long value = 0;
        while (in >> key >> value)
        {
            if (key == "LazyFree:")
                return value;
            in.ignore(256, '\n');    // the unit
        }
        return -1;
    }
#endif

    // Wait until the workers have been idle long enough to release the dirty
    // stacks. Where LazyFree is reported, wait (at most 5 s) for at least a
    // quarter of what the round's stacks should give back: the part of each
    // one below its resident page that its thread wrote. Otherwise, give the
    // workers a fixed time.
    void idle_phase()
    {
#if defined(HPX_TEST_LAZYFREE)
        if (lazyfree_kb() >= 0)
        {
            std::size_t const page = hpx::util::hardware::page_size();
            std::size_t const written =
                (std::max) (task_stack_size.load(std::memory_order_relaxed) / 2,
                    2 * page);
            auto const expected_kb =
                static_cast<long>(threads_per_round * (written - page) / 1024);

            auto const deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (lazyfree_kb() < expected_kb / 4 &&
                std::chrono::steady_clock::now() < deadline)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            HPX_TEST_LTE(expected_kb / 4, lazyfree_kb());
            return;
        }
#endif
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    int hpx_main()
    {
        for (std::size_t r = 0; r != rounds; ++r)
        {
            deep_round();
            idle_phase();
        }
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.stacks.unbind_on_reset=3"};

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
