//  Copyright (c) 2026 the-ivii
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/hardware.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

#if defined(HPX_HAVE_ADDRESS_SANITIZER)
#include <sanitizer/asan_interface.h>
#endif

namespace {
    using hpx::threads::invalid_thread_id;
    using hpx::threads::thread_schedule_state;
    using hpx::threads::coroutines::coroutine;
    using hpx::threads::coroutines::detail::coroutine_self;

    constexpr std::ptrdiff_t coroutine_stack_size = std::ptrdiff_t{256} * 1024;

    void yield()
    {
        coroutine_self::get_self()->yield(
            {thread_schedule_state::pending, invalid_thread_id});
    }

    HPX_NOINLINE void use_stack(unsigned int depth)
    {
        // Keep the writes observable in optimized builds. Run this test both
        // with real stack frames and with ASan's fake-stack detection enabled.
        unsigned char volatile data[2048];
        for (std::size_t i = 0; i != sizeof(data); ++i)
            data[i] = static_cast<unsigned char>(depth + i);

        if (depth != 0)
            use_stack(depth - 1);
        else
            yield();

        for (std::size_t i = 0; i != sizeof(data); ++i)
            HPX_TEST_EQ(data[i], static_cast<unsigned char>(depth + i));
    }

    struct yield_on_delete
    {
        void operator()(unsigned int* count) const
        {
            // This runs in m_fun.reset(), after the coroutine body returns.
            if (deep)
                use_stack(4);
            else
                yield();
            ++*count;
        }

        bool deep;
    };

    void test_recycling()
    {
        unsigned int destroyed = 0;
        auto make_function = [&](bool deep) {
            return [&, deep,
                       cleanup = std::unique_ptr<unsigned int, yield_on_delete>(
                           &destroyed, yield_on_delete{deep})](
                       coroutine::arg_type) {
                if (deep)
                    use_stack(8);
                else
                    yield();
                // Throw after resuming to exercise __asan_handle_no_return.
                // Keep alternate iterations shallow throughout cleanup.
                if (deep)
                {
                    bool caught = false;
                    try
                    {
                        throw std::runtime_error("resumed coroutine");
                    }
                    catch (std::runtime_error const&)
                    {
                        caught = true;
                    }
                    HPX_TEST(caught);
                }
                return coroutine::result_type{
                    thread_schedule_state::terminated, invalid_thread_id};
            };
        };

        coroutine c(
            make_function(true), invalid_thread_id, coroutine_stack_size);
        c.init();
#if defined(HPX_HAVE_ADDRESS_SANITIZER)
        void const* stack_bottom = nullptr;
        std::size_t stack_size = 0;
        auto const caller_fake_stack = __asan_get_current_fake_stack();
#endif
        for (unsigned int iteration = 0; iteration != 32; ++iteration)
        {
            if (iteration != 0)
                c.rebind(make_function(iteration % 2 == 0), invalid_thread_id);

            // The body yields once and the function's destructor once.
            for (unsigned int step = 0; step != 3; ++step)
            {
                auto const result = c();
                HPX_TEST_EQ(result.first,
                    step == 2 ? thread_schedule_state::terminated :
                                thread_schedule_state::pending);
#if defined(HPX_HAVE_ADDRESS_SANITIZER)
                // Windows discovers the fiber bounds on the first switch.
                if (iteration == 0 && step == 0)
                {
                    stack_bottom = c.impl()->asan_stack_bottom;
                    stack_size = c.impl()->asan_stack_size;
                }
                HPX_TEST_EQ(c.impl()->asan_stack_bottom, stack_bottom);
                HPX_TEST_EQ(c.impl()->asan_stack_size, stack_size);
                HPX_TEST_EQ(__asan_get_current_fake_stack(), caller_fake_stack);
#endif
            }
            HPX_TEST_EQ(destroyed, iteration + 1);
        }
    }

    void test_exception_and_direct_execution()
    {
        coroutine c(
            [](coroutine::arg_type) -> coroutine::result_type {
                use_stack(8);
                throw std::runtime_error("coroutine exit");
            },
            invalid_thread_id, coroutine_stack_size);
        HPX_TEST_EQ(c().first, thread_schedule_state::pending);
        bool caught = false;
        try
        {
            c();
        }
        catch (std::runtime_error const&)
        {
            caught = true;
        }
        HPX_TEST(caught);

        auto make_function = [] {
            return [](coroutine::arg_type) {
                return coroutine::result_type{
                    thread_schedule_state::terminated, invalid_thread_id};
            };
        };
        // Direct execution needs an enclosing coroutine. It must neither
        // advise that caller's stack nor require its own allocated stack.
        coroutine outer(
            [&](coroutine::arg_type) {
                auto* caller_self = coroutine_self::get_self();
                coroutine direct(
                    make_function(), invalid_thread_id, coroutine_stack_size);
                direct.invoke_directly();
                HPX_TEST(direct.impl()->exited());
                HPX_TEST_EQ(coroutine_self::get_self(), caller_self);

                direct.rebind(
                    [](coroutine::arg_type) -> coroutine::result_type {
                        throw std::runtime_error("direct coroutine exit");
                    },
                    invalid_thread_id);
                bool direct_caught = false;
                try
                {
                    direct.invoke_directly();
                }
                catch (std::runtime_error const&)
                {
                    direct_caught = true;
                }
                HPX_TEST(direct_caught);
                HPX_TEST(direct.impl()->exited());
                HPX_TEST_EQ(coroutine_self::get_self(), caller_self);

                c.rebind(make_function(), invalid_thread_id);
                c.invoke_directly();
                HPX_TEST(c.impl()->exited());
                HPX_TEST_EQ(coroutine_self::get_self(), caller_self);
                c.rebind(make_function(), invalid_thread_id);
                HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
                return coroutine::result_type{
                    thread_schedule_state::terminated, invalid_thread_id};
            },
            invalid_thread_id, coroutine_stack_size);
        HPX_TEST_EQ(outer().first, thread_schedule_state::terminated);
    }

#if defined(__linux) || defined(linux) || defined(__linux__) ||                \
    defined(__FreeBSD__)
#if defined(HPX_HAVE_THREAD_STACK_MMAP) && !defined(HPX_HAVE_ADDRESS_SANITIZER)
    // Write 2 KB of stack per level, without yielding (only the tests below
    // use it, so it is defined in their #if): about 2 KB times
    // (levels + 1) of the stack is touched. The check after the recursive
    // call keeps the compiler from turning it into a loop that reuses one
    // frame.
    HPX_NOINLINE void write_stack(unsigned int levels)
    {
        unsigned char volatile data[2048];
        for (std::size_t i = 0; i != sizeof(data); ++i)
            data[i] = static_cast<unsigned char>(levels + i);
        if (levels != 0)
            write_stack(levels - 1);
        HPX_TEST_EQ(data[0], static_cast<unsigned char>(levels));
    }
#endif

#if defined(HPX_HAVE_COROUTINE_COUNTERS) &&                                    \
    defined(HPX_HAVE_THREAD_STACK_MMAP) &&                                     \
    !defined(HPX_HAVE_ADDRESS_SANITIZER)
    // Run one coroutine that touches at least the given number of bytes of
    // its stack (2 KB per level of write_stack) and return whether its stack
    // was advised when it was recycled.
    bool advised_after(std::size_t bytes)
    {
        auto const levels = static_cast<unsigned int>(bytes / 2048);
        coroutine c(
            [levels](coroutine::arg_type) {
                write_stack(levels);
                return coroutine::result_type{
                    thread_schedule_state::terminated, invalid_thread_id};
            },
            invalid_thread_id, coroutine_stack_size);
        auto const unbinds = c.impl()->get_stack_unbind_count(false);
        HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
        return c.impl()->get_stack_unbind_count(false) != unbinds;
    }

    // hpx.stacks.keep_resident moves the watermark: threads that stay within
    // the resident part are not advised, deeper ones are, and nothing is
    // advised when the whole stack is kept. Depths are in pages, so the test
    // holds for any page size the stack has room for.
    void test_keep_resident()
    {
        namespace posix = hpx::threads::coroutines::detail::posix;
        std::size_t const page = hpx::util::hardware::page_size();
        auto const stack_size = static_cast<std::size_t>(coroutine_stack_size);
        if (stack_size < 8 * page)
            return;    // not enough pages for the depths below

        std::size_t const old_keep = posix::keep_resident;

        // The default (one page): a thread touching two pages is advised.
        posix::keep_resident = 0;
        HPX_TEST(advised_after(2 * page));

        // Two pages kept: half a page is not advised, three pages are.
        posix::keep_resident = 2 * page;
        HPX_TEST(!advised_after(page / 2));
        HPX_TEST(advised_after(3 * page));

        // Values are rounded up to pages: one byte more keeps three pages,
        // so two pages are not advised.
        posix::keep_resident = 2 * page + 1;
        HPX_TEST(!advised_after(2 * page));

        // The whole stack kept: never advised.
        posix::keep_resident = stack_size;
        HPX_TEST(!advised_after(3 * page));

        // Values close to the largest std::size_t keep the whole stack as
        // well (no overflow when they are rounded up to pages).
        posix::keep_resident = (std::numeric_limits<std::size_t>::max)();
        HPX_TEST(!advised_after(3 * page));

        posix::keep_resident = old_keep;
    }
#endif

#if defined(HPX_HAVE_THREAD_STACK_MMAP) && !defined(HPX_HAVE_ADDRESS_SANITIZER)
    // hpx.stacks.unbind_on_reset=3: when a thread that went below the
    // resident part ends, its stack is only marked as dirty, and its
    // watermark restored. release_stack advises it later, once; a thread
    // that stays within the resident part leaves no mark.
    void test_release_dirty_stack()
    {
        namespace posix = hpx::threads::coroutines::detail::posix;
        std::size_t const page = hpx::util::hardware::page_size();
        if (static_cast<std::size_t>(coroutine_stack_size) < 8 * page)
            return;    // not enough pages for the depths below

        // Four pages kept: a thread touching half a page (with its frames
        // and the coroutine's own) stays well within the resident part, one
        // touching six pages goes below it.
        std::size_t const old_keep = posix::keep_resident;
        posix::keep_resident = 4 * page;

        // a function touching at least the given number of bytes of stack
        auto const make_function = [](std::size_t bytes) {
            auto const levels = static_cast<unsigned int>(bytes / 2048);
            return [levels](coroutine::arg_type) {
                write_stack(levels);
                return coroutine::result_type{
                    thread_schedule_state::terminated, invalid_thread_id};
            };
        };

#if defined(HPX_HAVE_COROUTINE_COUNTERS)
        auto const unbinds = [](coroutine& c) {
            return c.impl()->get_stack_unbind_count(false);
        };
#endif

        // shallow: no mark, nothing to release
        coroutine c(
            make_function(page / 2), invalid_thread_id, coroutine_stack_size);
        HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
        HPX_TEST(!c.stack_dirty());
        HPX_TEST(!c.release_stack());

        // deep: marked, but not advised when the thread ends
        c.rebind(make_function(6 * page), invalid_thread_id);
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
        auto const before = unbinds(c);
#endif
        HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
        HPX_TEST(c.stack_dirty());
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
        HPX_TEST_EQ(unbinds(c), before);
#endif

        // a shallow thread on a dirty stack: the rebind clears the mark,
        // and the thread's exit marks the stack again, since the pages of
        // the thread before are still to be released
        c.rebind(make_function(page / 2), invalid_thread_id);
        HPX_TEST(!c.stack_dirty());
        HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
        HPX_TEST(c.stack_dirty());

        // a thread on a dirty stack that is suspended deep in it: it isn't
        // marked while its frames live there, so release_stack can't advise
        // them; resumed, it finds its data (use_stack checks it), and its
        // exit marks the stack
        c.rebind(
            [levels = static_cast<unsigned int>(6 * page / 2048)](
                coroutine::arg_type) {
                use_stack(levels);
                return coroutine::result_type{
                    thread_schedule_state::terminated, invalid_thread_id};
            },
            invalid_thread_id);
        HPX_TEST(!c.stack_dirty());
        HPX_TEST_EQ(c().first, thread_schedule_state::pending);
        HPX_TEST(!c.stack_dirty());
        HPX_TEST(!c.release_stack());
        HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
        HPX_TEST(c.stack_dirty());

        // released once: advised (where MADV_FREE exists), then clean
#if defined(MADV_FREE)
        HPX_TEST(c.release_stack());
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
        HPX_TEST_EQ(unbinds(c), before + 1);
#endif
#else
        HPX_TEST(!c.release_stack());
#endif
        HPX_TEST(!c.stack_dirty());
        HPX_TEST(!c.release_stack());

        // the watermark was restored: the next deep thread marks it again
        c.rebind(make_function(6 * page), invalid_thread_id);
        HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
        HPX_TEST(c.stack_dirty());
        c.release_stack();
        HPX_TEST(!c.stack_dirty());

        // the whole stack kept: there is nothing to release, so a deep
        // thread leaves no mark
        posix::keep_resident = static_cast<std::size_t>(coroutine_stack_size);
        c.rebind(make_function(6 * page), invalid_thread_id);
        HPX_TEST_EQ(c().first, thread_schedule_state::terminated);
        HPX_TEST(!c.stack_dirty());

        posix::keep_resident = old_keep;
    }
#endif
#endif
}    // namespace

int main()
{
#if defined(__linux) || defined(linux) || defined(__linux__) ||                \
    defined(__FreeBSD__)
    namespace posix = hpx::threads::coroutines::detail::posix;
    int const old_mode = posix::unbind_on_reset;
    bool const old_guard_pages = posix::use_guard_pages;
    for (bool guard_pages : {false, true})
    {
        posix::use_guard_pages = guard_pages;
        for (int mode = 0; mode != 4; ++mode)
        {
            posix::unbind_on_reset = mode;
#if defined(HPX_HAVE_COROUTINE_COUNTERS) &&                                    \
    defined(HPX_HAVE_THREAD_STACK_MMAP) &&                                     \
    !defined(HPX_HAVE_ADDRESS_SANITIZER)
#if defined(MADV_FREE)
            if (mode != 0)
#else
            if (mode == 2)
#endif
            {
                coroutine fresh(
                    [](coroutine::arg_type) {
                        return coroutine::result_type{
                            thread_schedule_state::terminated,
                            invalid_thread_id};
                    },
                    invalid_thread_id, coroutine_stack_size);
                auto const unbinds =
                    fresh.impl()->get_stack_unbind_count(false);
                HPX_TEST_EQ(fresh().first, thread_schedule_state::terminated);
                HPX_TEST_EQ(
                    fresh.impl()->get_stack_unbind_count(false), unbinds);
            }
#endif
#if defined(HPX_HAVE_COROUTINE_COUNTERS) &&                                    \
    defined(HPX_HAVE_THREAD_STACK_MMAP) &&                                     \
    !defined(HPX_HAVE_ADDRESS_SANITIZER)
#if defined(MADV_FREE)
            if (mode == 1 || mode == 2)
#else
            if (mode == 2)
#endif
                test_keep_resident();
#endif
#if defined(HPX_HAVE_THREAD_STACK_MMAP) && !defined(HPX_HAVE_ADDRESS_SANITIZER)
            if (mode == 3)
                test_release_dirty_stack();
#endif
            test_recycling();
            test_exception_and_direct_execution();
        }
    }
    posix::use_guard_pages = old_guard_pages;
    posix::unbind_on_reset = old_mode;
#else
    test_recycling();
    test_exception_and_direct_execution();
#endif
    return hpx::util::report_errors();
}
