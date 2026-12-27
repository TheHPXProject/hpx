//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The checks shared by the thread_tsan_fibers_* tests. They look at the
// ThreadSanitizer fiber annotations of the coroutine context switches from the
// point of view of HPX threads, i.e. with a running HPX runtime. Without
// ThreadSanitizer they only check that the HPX threads run.
//
// See issue #8499 and libs/core/coroutines/tests/unit/coroutine_tsan_fibers.cpp
// for the checks that do not need the runtime.

#pragma once

#include <hpx/future.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <vector>

#if defined(HPX_HAVE_THREAD_SANITIZER)
#include <sanitizer/tsan_interface.h>
#endif

namespace tsan_fiber_checks {

    inline void* current_fiber() noexcept
    {
#if defined(HPX_HAVE_THREAD_SANITIZER)
        return __tsan_get_current_fiber();
#else
        return nullptr;
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
    // HPX threads that are suspended at the same time are alive at the same
    // time, so each of them runs on a fiber of its own. This holds for HPX
    // threads that share a worker thread as well: they only take turns.
    inline void test_one_fiber_per_hpx_thread()
    {
        constexpr std::size_t num_threads = 8;

        std::vector<void*> fibers(num_threads, nullptr);
        std::atomic<std::size_t> registered{0};

        std::vector<hpx::future<void>> futures;
        futures.reserve(num_threads);

        for (std::size_t i = 0; i != num_threads; ++i)
        {
            futures.push_back(hpx::async([&, i]() {
                fibers[i] = current_fiber();

                // stay alive until every HPX thread has recorded its fiber
                registered.fetch_add(1, std::memory_order_relaxed);
                while (
                    registered.load(std::memory_order_relaxed) != num_threads)
                {
                    hpx::this_thread::yield();
                }
            }));
        }
        hpx::wait_all(futures);

#if defined(HPX_HAVE_THREAD_SANITIZER)
        for (std::size_t i = 0; i != num_threads; ++i)
        {
            HPX_TEST(fibers[i] != nullptr);
            for (std::size_t j = i + 1; j != num_threads; ++j)
            {
                HPX_TEST(fibers[i] != fibers[j]);
            }
        }
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
    // A suspended HPX thread is resumed by whichever worker thread is free.
    // It keeps its fiber across every suspension, so a lock taken before a
    // suspension is released by the same fiber after it.
    inline void test_fiber_kept_across_suspension(
        std::size_t const iterations = 200)
    {
        constexpr std::size_t num_threads = 4;

        std::vector<hpx::future<void>> futures;
        futures.reserve(num_threads);

        for (std::size_t i = 0; i != num_threads; ++i)
        {
            futures.push_back(hpx::async([iterations]() {
                void* const fiber = current_fiber();
#if defined(HPX_HAVE_THREAD_SANITIZER)
                HPX_TEST(fiber != nullptr);
#endif
                for (std::size_t k = 0; k != iterations; ++k)
                {
                    hpx::this_thread::suspend(std::chrono::milliseconds(1));
                    HPX_TEST_EQ(current_fiber(), fiber);
                }
            }));
        }
        hpx::wait_all(futures);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Short HPX threads run one after the other, so the runtime hands the
    // thread_data objects and their stacks (and with them the fibers) back to
    // its free lists and reuses them. Every run has to start on a fiber of its
    // own: a recycled coroutine starts at its trampoline again, the frames of
    // the run before it are never popped.
    inline void test_recycled_threads(std::size_t const iterations = 2000)
    {
        for (std::size_t i = 0; i != iterations; ++i)
        {
            hpx::async([]() {
                void* const fiber = current_fiber();
#if defined(HPX_HAVE_THREAD_SANITIZER)
                HPX_TEST(fiber != nullptr);
#endif
                hpx::this_thread::yield();
                HPX_TEST_EQ(current_fiber(), fiber);
            }).get();
        }
    }
}    // namespace tsan_fiber_checks
