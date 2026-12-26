//  Copyright (c) 2026 LSUDOKO
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks that every coroutine runs on its own ThreadSanitizer fiber, that a
// yield returns to the fiber of whoever resumed it, and that a coroutine that
// moves between OS threads keeps its fiber. Without TSan this only checks
// that the coroutines run.

#include <hpx/config.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <thread>

#if defined(HPX_HAVE_THREAD_SANITIZER)
#include <sanitizer/tsan_interface.h>
#endif

namespace {
    using hpx::threads::invalid_thread_id;
    using hpx::threads::thread_schedule_state;
    using hpx::threads::coroutines::coroutine;
    using hpx::threads::coroutines::detail::coroutine_self;

    constexpr std::ptrdiff_t coroutine_stack_size = std::ptrdiff_t{64} * 1024;

    void* current_fiber() noexcept
    {
#if defined(HPX_HAVE_THREAD_SANITIZER)
        return __tsan_get_current_fiber();
#else
        return nullptr;
#endif
    }

    // std::mutex must be unlocked by the thread that locked it, so the
    // migration test uses this lock instead. The annotations make TSan check
    // that it is unlocked by its owner, which is the fiber, not the OS thread.
    class fiber_lock
    {
    public:
        fiber_lock() noexcept
        {
#if defined(HPX_HAVE_THREAD_SANITIZER)
            __tsan_mutex_create(this, 0);
#endif
        }

        fiber_lock(fiber_lock const&) = delete;
        fiber_lock& operator=(fiber_lock const&) = delete;

        ~fiber_lock()
        {
#if defined(HPX_HAVE_THREAD_SANITIZER)
            __tsan_mutex_destroy(this, 0);
#endif
        }

        void lock() noexcept
        {
#if defined(HPX_HAVE_THREAD_SANITIZER)
            __tsan_mutex_pre_lock(this, 0);
#endif
            while (flag.test_and_set(std::memory_order_acquire))
                std::this_thread::yield();
#if defined(HPX_HAVE_THREAD_SANITIZER)
            __tsan_mutex_post_lock(this, 0, 0);
#endif
        }

        void unlock() noexcept
        {
#if defined(HPX_HAVE_THREAD_SANITIZER)
            __tsan_mutex_pre_unlock(this, 0);
#endif
            flag.clear(std::memory_order_release);
#if defined(HPX_HAVE_THREAD_SANITIZER)
            __tsan_mutex_post_unlock(this, 0);
#endif
        }

    private:
        std::atomic_flag flag = ATOMIC_FLAG_INIT;
    };

    void yield()
    {
        coroutine_self::get_self()->yield(
            {thread_schedule_state::pending, invalid_thread_id});
    }

    coroutine::result_type terminated()
    {
        return {thread_schedule_state::terminated, invalid_thread_id};
    }

    // Two coroutines that are alive at the same time run on two fibers,
    // neither of them the caller's, and each keeps its fiber over a yield.
    void test_fiber_identity()
    {
        void* const caller = current_fiber();
        void* fibers[2] = {nullptr, nullptr};

        auto make_function = [&](std::size_t i) {
            return [&, i](coroutine::arg_type) {
                fibers[i] = current_fiber();
                yield();
                HPX_TEST_EQ(current_fiber(), fibers[i]);
                return terminated();
            };
        };

        coroutine c0(make_function(0), invalid_thread_id, coroutine_stack_size);
        coroutine c1(make_function(1), invalid_thread_id, coroutine_stack_size);

        HPX_TEST_EQ(c0().first, thread_schedule_state::pending);
        HPX_TEST_EQ(current_fiber(), caller);
        HPX_TEST_EQ(c1().first, thread_schedule_state::pending);
        HPX_TEST_EQ(current_fiber(), caller);

#if defined(HPX_HAVE_THREAD_SANITIZER)
        HPX_TEST_NEQ(fibers[0], caller);
        HPX_TEST_NEQ(fibers[1], caller);
        HPX_TEST_NEQ(fibers[0], fibers[1]);
#endif

        HPX_TEST_EQ(c0().first, thread_schedule_state::terminated);
        HPX_TEST_EQ(c1().first, thread_schedule_state::terminated);
        HPX_TEST_EQ(current_fiber(), caller);
    }

    // A recycled coroutine starts again at the trampoline. Its frames from
    // the run before are never popped, so every run needs a fresh fiber or
    // TSan's shadow stack fills up.
    void test_recycling()
    {
        void* const caller = current_fiber();
        unsigned int runs = 0;

        auto make_function = [&] {
            return [&](coroutine::arg_type) {
#if defined(HPX_HAVE_THREAD_SANITIZER)
                HPX_TEST_NEQ(current_fiber(), caller);
#endif
                yield();
                ++runs;
                return terminated();
            };
        };

        constexpr unsigned int iterations = 20000;
        coroutine c(make_function(), invalid_thread_id, coroutine_stack_size);
        for (unsigned int i = 0; i != iterations; ++i)
        {
            if (i != 0)
                c.rebind(make_function(), invalid_thread_id);

            HPX_TEST_EQ(c().first, thread_schedule_state::pending);
            HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
            HPX_TEST_EQ(current_fiber(), caller);
        }
        HPX_TEST_EQ(runs, iterations);
    }

    // HPX resumes a suspended thread on whichever worker is free. A lock
    // taken before the yield and released after it is released by the same
    // fiber, even though the OS thread changed.
    void test_migration()
    {
        fiber_lock mtx;
        void* fiber = nullptr;
        int value = 0;

        coroutine c(
            [&](coroutine::arg_type) {
                fiber = current_fiber();
                mtx.lock();
                ++value;
                yield();
                HPX_TEST_EQ(current_fiber(), fiber);
                ++value;
                yield();
                HPX_TEST_EQ(current_fiber(), fiber);
                mtx.unlock();
                ++value;
                return terminated();
            },
            invalid_thread_id, coroutine_stack_size);

        auto resume = [&](thread_schedule_state expected) {
            void* const caller = current_fiber();
            HPX_TEST_EQ(c().first, expected);
            HPX_TEST_EQ(current_fiber(), caller);
        };

        std::thread(resume, thread_schedule_state::pending).join();
        std::thread(resume, thread_schedule_state::pending).join();
        std::thread(resume, thread_schedule_state::terminated).join();

        HPX_TEST_EQ(value, 3);
    }
}    // namespace

int main()
{
    test_fiber_identity();
    test_recycling();
    test_migration();

    return hpx::util::report_errors();
}
