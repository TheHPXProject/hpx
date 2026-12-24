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
// own writes, also on stacks released before. On Linux, the memory the threads
// wrote has to be given back during each idle phase: the resident memory that
// the kernel can't simply drop (the resident set of /proc/self/statm less
// LazyFree of /proc/self/smaps_rollup) has to fall below what it was while the
// threads held their written stacks. A stack advised with MADV_FREE leaves it
// (its pages count as LazyFree), and so does a stack that is unmapped later,
// when a scheduler destroys idle thread objects (shared-priority can): then
// LazyFree falls again, together with the resident set. Growth of the
// resident memory over a round can't tell: later rounds reuse stacks that are
// resident already. The runtime's own memory grows in the first round, which
// isn't checked for that reason. (The coroutine counters can't be used here:
// the test links HPX as a shared library and would read a copy of its own.)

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

    // the process's memory, in KB (-1: not known)
    struct memory_kb
    {
        long resident = -1;    // resident set - LazyFree
        long lazyfree = -1;    // advised with MADV_FREE, not reclaimed yet
    };

#if (defined(__linux) || defined(linux) || defined(__linux__)) &&              \
    defined(HPX_HAVE_THREAD_STACK_MMAP) &&                                     \
    !defined(HPX_HAVE_ADDRESS_SANITIZER) && defined(MADV_FREE)
#define HPX_TEST_MEMORY

    // The resident set of the process, in KB, from /proc/self/statm (its
    // second field, in pages), -1 if it can't be read. These are the
    // kernel's counters of the process. The Rss of /proc/self/smaps_rollup
    // can't be used for it: smaps_rollup sums over the mappings and may
    // skip some of them while other threads map or unmap memory (seen with
    // shared-priority, whose workers unmap stacks while the test measures).
    long read_resident_kb()
    {
        std::ifstream in("/proc/self/statm");
        long size = -1;
        long resident = -1;
        if (!(in >> size >> resident))
            return -1;
        return resident *
            static_cast<long>(hpx::util::hardware::page_size() / 1024);
    }

    // LazyFree of the process, in KB, from /proc/self/smaps_rollup; -1 where
    // the kernel doesn't report it (it came with Linux 4.14). The file starts
    // with a line for the whole address range, then one line per field
    // ("LazyFree:   1234 kB"). Pages advised with MADV_FREE stay in the
    // resident set until the kernel reclaims them.
    long read_lazyfree_kb()
    {
        std::ifstream in("/proc/self/smaps_rollup");
        std::string line;
        constexpr char key[] = "LazyFree:";
        constexpr std::size_t n = sizeof(key) - 1;
        while (std::getline(in, line))
        {
            if (line.compare(0, n, key) == 0)
                return std::stol(line.substr(n));
        }
        return -1;
    }

    memory_kb read_memory()
    {
        long const resident = read_resident_kb();
        long const lazyfree = read_lazyfree_kb();
        if (resident < 0 || lazyfree < 0)
            return {};
        return {resident - lazyfree, lazyfree};
    }
#endif

    // Run threads_per_round threads at once, each writing about half of its
    // (small) stack, far below the resident part (one page by default).
    // launch::task makes each one a thread of its own, with its own stack;
    // the first latch keeps all of them alive at the same time, so that they
    // need different stacks. Returns the process's memory measured while all
    // of them have written their stacks and none has ended yet (the second
    // and third latch), so that no stack of the round can have been released
    // or unmapped before.
    memory_kb deep_round()
    {
        auto const count = static_cast<std::ptrdiff_t>(threads_per_round);
        hpx::latch all_started(count + 1);
        hpx::latch all_written(count + 1);
        hpx::latch measured(1);

        std::vector<hpx::future<bool>> results;
        results.reserve(threads_per_round);
        for (std::size_t i = 0; i != threads_per_round; ++i)
        {
            results.push_back(hpx::async(
                hpx::launch::task, [&all_started, &all_written, &measured] {
                    all_started.arrive_and_wait();

                    // half of this thread's own stack, at least two pages
                    std::size_t const page = hpx::util::hardware::page_size();
                    auto const stack_size =
                        static_cast<std::size_t>(hpx::threads::get_stack_size(
                            hpx::threads::get_self_id()));
                    task_stack_size.store(
                        stack_size, std::memory_order_relaxed);
                    bool const ok = write_stack(static_cast<unsigned int>(
                        (std::max) (stack_size / 2, 2 * page) / 2048));

                    all_written.arrive_and_wait();
                    measured.wait();
                    return ok;
                }));
        }
        all_started.arrive_and_wait();
        all_written.arrive_and_wait();

#if defined(HPX_TEST_MEMORY)
        memory_kb const memory = read_memory();
#else
        memory_kb const memory;
#endif
        measured.count_down(1);

        for (auto& r : results)
            HPX_TEST(r.get());
        return memory;
    }

    // Wait until the workers have been idle long enough to give back what
    // the round's threads wrote below their resident page: until the
    // resident memory (resident set - LazyFree) has dropped by half of it
    // since the threads had written their stacks (during_round). Each worker
    // releases the stacks of its own queues, only once it has been idle for
    // a while (hpx.max_idle_loop_count rounds), and every wake-up of this
    // thread gives its worker work, which starts that count anew. The waits
    // between the checks therefore double, from 100 ms to 3.2 s (6.3 s in
    // all). Where the kernel doesn't report the memory, give the workers a
    // fixed time.
    void idle_phase([[maybe_unused]] memory_kb during_round)
    {
#if defined(HPX_TEST_MEMORY)
        if (during_round.resident >= 0)
        {
            std::size_t const page = hpx::util::hardware::page_size();
            std::size_t const written =
                (std::max) (task_stack_size.load(std::memory_order_relaxed) / 2,
                    2 * page);
            auto const written_kb =
                static_cast<long>(threads_per_round * (written - page) / 1024);

            // a sample that couldn't be read counts as nothing given back:
            // the next check reads again, and the test fails if none could
            long given_back_kb = 0;
            auto const given_back = [&] {
                memory_kb const now = read_memory();
                given_back_kb = now.resident >= 0 ?
                    during_round.resident - now.resident :
                    0;
                return given_back_kb;
            };
            for (std::chrono::milliseconds wait(100);
                given_back() < written_kb / 2 &&
                wait <= std::chrono::milliseconds(3200);
                wait *= 2)
            {
                hpx::this_thread::sleep_for(wait);
            }
            HPX_TEST_LTE(written_kb / 2, given_back_kb);
            return;
        }
#endif
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    int hpx_main()
    {
        // a first round that isn't checked: the runtime's own memory grows
        // when it first runs threads and timers (the sleep), which would
        // hide part of what the first checked round gives back
        deep_round();
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));

        for (std::size_t r = 0; r != rounds; ++r)
            idle_phase(deep_round());
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
#if defined(__linux) || defined(linux) || defined(__linux__) ||                \
    defined(__FreeBSD__)
    // the setting exists only where HPX advises stacks (see
    // runtime_configuration.cpp); elsewhere the test checks only that every
    // thread sees its own writes
    init_args.cfg = {"hpx.stacks.unbind_on_reset=3"};
#endif

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
