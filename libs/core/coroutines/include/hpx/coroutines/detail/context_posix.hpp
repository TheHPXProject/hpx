//  Copyright (c) 2006, Giovanni P. Deretta
//
//  This code may be used under either of the following two licences:
//
//  Permission is hereby granted, free of charge, to any person obtaining a copy
//  of this software and associated documentation files (the "Software"), to deal
//  in the Software without restriction, including without limitation the rights
//  to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
//  copies of the Software, and to permit persons to whom the Software is
//  furnished to do so, subject to the following conditions:
//
//  The above copyright notice and this permission notice shall be included in
//  all copies or substantial portions of the Software.
//
//  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
//  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
//  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
//  THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
//  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
//  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
//  THE SOFTWARE. OF SUCH DAMAGE.
//
//  Or:
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// NOTE (per http://lists.apple.com/archives/darwin-dev/2008/Jan/msg00232.html):
// > Why the bus error? What am I doing wrong?
// This is a known issue where getcontext(3) is writing past the end of the
// ucontext_t struct when _XOPEN_SOURCE is not defined (rdar://problem/5578699 ).
// As a workaround, define _XOPEN_SOURCE before including ucontext.h.
#if defined(__APPLE__) && !defined(_XOPEN_SOURCE)
#define _XOPEN_SOURCE
// However, the above #define will only affect <ucontext.h> if it has not yet
// been #included by something else!
#if defined(_STRUCT_UCONTEXT)
#error You must #include coroutine headers before anything that #includes <ucontext.h>
#endif
#endif

#include <hpx/assert.hpp>
#include <hpx/coroutines/signal_handler_debugging.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/modules/util.hpp>

// include unistd.h conditionally to check for POSIX version. Not all OSs have
// the unistd header...
#if defined(HPX_HAVE_UNISTD_H)
#include <unistd.h>
#endif

#include <hpx/config.hpp>

#if defined(__FreeBSD__) ||                                                    \
    (defined(_XOPEN_UNIX) && defined(_XOPEN_VERSION) &&                        \
        _XOPEN_VERSION >= 500) ||                                              \
    defined(__bgq__) || defined(__powerpc__) || defined(__s390x__)

// OS X 10.4 -- despite passing the test above -- doesn't support
// swapcontext() et al. Use GNU Pth workalike functions.
#if defined(__APPLE__) && (__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ < 1050)

#include <cerrno>
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <limits>
#endif

#include "pth/pth.h"

namespace hpx::threads::coroutines::detail ::posix::pth {

    inline int check_(int rc) noexcept
    {
        // The makecontext() functions return zero for success, nonzero for
        // error. The Pth library returns TRUE for success, FALSE for error,
        // with errno set to the nonzero error in the latter case. Map the Pth
        // returns to ucontext style.
        return rc ? 0 : errno;
    }
}    // namespace hpx::threads::coroutines::detail::posix::pth

#define HPX_COROUTINE_POSIX_IMPL "Pth implementation"
#define HPX_COROUTINE_DECLARE_CONTEXT(name) pth_uctx_t name
#define HPX_COROUTINE_CREATE_CONTEXT(ctx)                                      \
    ::hpx::threads::coroutines::detail::posix::pth::check_(                    \
        pth_uctx_create(&(ctx)))
#define HPX_COROUTINE_MAKE_CONTEXT(                                            \
    ctx, stack, size, startfunc, startarg, exitto)                             \
    /* const sigset_t* sigmask = nullptr: we don't expect per-context */       \
    /* signal masks */                                                         \
    ::hpx::threads::coroutines::detail::posix::pth::check_(                    \
        pth_uctx_make(*(ctx), static_cast<char*>(stack), (size), nullptr,      \
            (startfunc), (startarg), (exitto)))
#define HPX_COROUTINE_SWAP_CONTEXT(from, to)                                   \
    ::hpx::threads::coroutines::detail::posix::pth::check_(                    \
        pth_uctx_switch(*(from), *(to)))
#define HPX_COROUTINE_DESTROY_CONTEXT(ctx)                                     \
    ::hpx::threads::coroutines::detail::posix::pth::check_(                    \
        pth_uctx_destroy(ctx))

#else    // generic Posix platform (e.g. OS X >= 10.5)

// makecontext based context implementation. Should be available on all SuSv2
// compliant UNIX systems.
//
// NOTE: this implementation is not optimal as the makecontext API saves and
// restore the signal mask. This requires a system call for every context switch
// that really kills performance. Still is very portable and guaranteed to work.
//
// NOTE2: makecontext and friends are declared obsolescent in SuSv3, but it is
// unlikely that they will be removed any time soon.

#include <cstddef>    // ptrdiff_t
#include <ucontext.h>

#if defined(HPX_HAVE_STACKOVERFLOW_DETECTION)

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <signal.h>
#include <strings.h>

// The SIGSEGV handler prints a stack trace, which took about 16 KB of the
// alternate stack in a GCC debug build; MINSIGSTKSZ + 4096 can be less than
// that. SIGSTKSZ is used instead if it is larger.
#if !defined(SEGV_STACK_SIZE)
#define SEGV_STACK_SIZE (static_cast<std::size_t>(64) * 1024)
#endif

#endif

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iomanip>
#include <iostream>
#endif

namespace hpx::threads::coroutines::detail::posix::ucontext {

    inline int make_context(::ucontext_t* ctx, void* stack, std::ptrdiff_t size,
        void (*startfunc)(void*), void* startarg,
        ::ucontext_t* exitto = nullptr)
    {
        int error = ::getcontext(ctx);
        if (error)
            return error;

        ctx->uc_stack.ss_sp = (char*) stack;
        ctx->uc_stack.ss_size = size;
        ctx->uc_link = exitto;

        // makecontext can't fail.
        using ctx_main = void (*)();
        ::makecontext(ctx, reinterpret_cast<ctx_main>(startfunc), 1, startarg);
        return 0;
    }
}    // namespace hpx::threads::coroutines::detail::posix::ucontext

#define HPX_COROUTINE_POSIX_IMPL "ucontext implementation"
#define HPX_COROUTINE_DECLARE_CONTEXT(name) ::ucontext_t name
#define HPX_COROUTINE_CREATE_CONTEXT(ctx) /* nop */
#define HPX_COROUTINE_MAKE_CONTEXT(                                            \
    ctx, stack, size, startfunc, startarg, exitto)                             \
    ::hpx::threads::coroutines::detail::posix::ucontext::make_context(         \
        ctx, stack, size, startfunc, startarg, exitto)
#define HPX_COROUTINE_SWAP_CONTEXT(pfrom, pto) ::swapcontext((pfrom), (pto))
#define HPX_COROUTINE_DESTROY_CONTEXT(ctx) /* nop */

#endif    // generic Posix platform

#include <hpx/coroutines/detail/get_stack_pointer.hpp>
#include <hpx/coroutines/detail/posix_utility.hpp>
#include <hpx/coroutines/detail/swap_context.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif
#include <signal.h>    // SIGSTKSZ

namespace hpx::threads::coroutines {

    // some platforms need special preparation of the main thread
    struct prepare_main_thread
    {
        prepare_main_thread() = default;
    };

    namespace detail::posix {

        // Posix implementation for the context_impl_base class.
        //
        // @note context_impl is not required to be consistent. If not
        //       initialized it can only be swapped out, not in (at that point
        //       it will be initialized).
        class ucontext_context_impl_base : detail::context_impl_base
        {
        public:
            // on some platforms SIGSTKSZ resolves to a syscall, we can't make
            // this constexpr
            HPX_CORE_EXPORT static std::ptrdiff_t default_stack_size;

            ucontext_context_impl_base()
            {
                HPX_COROUTINE_CREATE_CONTEXT(m_ctx);
            }
            ~ucontext_context_impl_base()
            {
                HPX_COROUTINE_DESTROY_CONTEXT(m_ctx);
            }

        private:
            /*
             * Free function. Saves the current context in @p from
             * and restores the context in @p to.
             */
            friend void swap_context(ucontext_context_impl_base& from,
                ucontext_context_impl_base const& to, default_hint)
            {
                [[maybe_unused]] int error =
                    HPX_COROUTINE_SWAP_CONTEXT(&from.m_ctx, &to.m_ctx);
                HPX_ASSERT(error == 0);
            }

        protected:
            HPX_COROUTINE_DECLARE_CONTEXT(m_ctx);
        };

        // heuristic value 1 kilobyte
        inline constexpr std::size_t const
            coroutine_stackoverflow_addr_epsilon = 1000UL;

        template <typename CoroutineImpl>
        class ucontext_context_impl : public ucontext_context_impl_base
        {
        public:
            HPX_NON_COPYABLE(ucontext_context_impl);

        public:
            using context_impl_base = ucontext_context_impl_base;

            /**
             * Create a context that on restore invokes Functor on
             *  a new stack. The stack size can be optionally specified.
             */
            explicit ucontext_context_impl(std::ptrdiff_t stack_size = -1)
              : m_stack_size(
                    stack_size == -1 ? this->default_stack_size : stack_size)
              , m_stack(nullptr)
              , funp_(&trampoline<CoroutineImpl>)
            {
            }

            void init()
            {
                if (m_stack != nullptr)
                    return;

                m_stack = alloc_stack(static_cast<std::size_t>(m_stack_size));
                if (m_stack == nullptr)
                {
                    throw std::runtime_error(
                        "could not allocate memory for stack");
                }

                posix::watermark_stack(
                    m_stack, static_cast<std::size_t>(m_stack_size));

                [[maybe_unused]] int error = HPX_COROUTINE_MAKE_CONTEXT(
                    &m_ctx, m_stack, m_stack_size, funp_, this, nullptr);

                HPX_ASSERT(error == 0);

#if defined(HPX_HAVE_STACKOVERFLOW_DETECTION)
                // concept inspired by the following links:
                //
                // https://rethinkdb.com/blog/handling-stack-overflow-on-custom-stacks/
                // http://www.evanjones.ca/software/threading.html
                //
                if (register_signal_handler)
                {
                    // sigaltstack is per OS thread: one alternate stack serves
                    // every coroutine the thread runs, instead of leaking one
                    // per context. At thread exit it is disabled if still
                    // installed and freed, unless the thread still runs on it.
                    struct alt_stack
                    {
                        void install() noexcept
                        {
                            // allocated once per thread; after a failed mapping
                            // the next context on this thread tries again
                            if (stack.ss_sp != nullptr)
                                return;

                            std::size_t size = SEGV_STACK_SIZE;
                            if (size < static_cast<std::size_t>(SIGSTKSZ))
                                size = static_cast<std::size_t>(SIGSTKSZ);
                            stack.ss_sp =
                                coroutines::detail::posix::alloc_signal_stack(
                                    size);
                            stack.ss_flags = 0;
                            stack.ss_size = size;
                            if (stack.ss_sp != nullptr)
                                sigaltstack(&stack, nullptr);
                        }

                        ~alt_stack()
                        {
                            stack_t current{};
                            if (sigaltstack(nullptr, &current) == 0 &&
                                current.ss_sp == stack.ss_sp)
                            {
                                stack_t disable{};
                                disable.ss_flags = SS_DISABLE;
                                if (sigaltstack(&disable, nullptr) != 0)
                                    return;
                            }
                            if (stack.ss_sp != nullptr)
                            {
                                coroutines::detail::posix::free_signal_stack(
                                    stack.ss_sp, stack.ss_size);
                            }
                        }

                        stack_t stack{};
                    };
                    thread_local alt_stack segv_stack;
                    segv_stack.install();

                    // The handler stays installed for a second SIGSEGV:
                    // terminate_on_signal waits for the reporting thread, or
                    // restores the default action for a fault on the thread
                    // that reports.
                    std::memset(&action, '\0', sizeof(action));
                    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
                    action.sa_sigaction =
                        &ucontext_context_impl::sigsegv_handler;

                    sigemptyset(&action.sa_mask);
                    sigaddset(&action.sa_mask, SIGSEGV);
                    sigaction(SIGSEGV, &action, nullptr);
                }
#endif
            }

#if defined(HPX_HAVE_STACKOVERFLOW_DETECTION)
            // This handler replaces the one of the runtime for SIGSEGV (see
            // hpx::set_error_handlers), so it reports every fault, not only
            // stack overflows, as in context_linux_x86.hpp.
            // terminate_on_signal doesn't return, and does only what is safe
            // in a signal handler.
            static void sigsegv_handler(
                int signum, siginfo_t* infoptr, void* ctxptr)
            {
                // sent by kill or pthread_kill: there is no faulting address
                // to compare with the stack pointer
                if (!is_signal_from_fault(infoptr))
                {
                    terminate_on_signal(signum, infoptr);
                }

                ucontext_t* uc_ctx = static_cast<ucontext_t*>(ctxptr);
                char* sigsegv_ptr = static_cast<char*>(infoptr->si_addr);

                // As in context_linux_x86.hpp, compare with the stack pointer
                // of the faulting code, not uc_stack, which is the signal
                // stack. Untested: the register names are those of Linux ppc64
                // and s390x, every other target reports no overflow.
#if defined(__linux__) && defined(__powerpc64__)
                auto const sp = uc_ctx->uc_mcontext.gp_regs[1];
#elif defined(__linux__) && defined(__s390x__)
                auto const sp = uc_ctx->uc_mcontext.gregs[15];
#else
                (void) uc_ctx;
                std::uintptr_t const sp = 0;
#endif
                char* stk_ptr =
                    reinterpret_cast<char*>(static_cast<std::uintptr_t>(sp));

                std::ptrdiff_t addr_delta = (sigsegv_ptr > stk_ptr) ?
                    (sigsegv_ptr - stk_ptr) :
                    (stk_ptr - sigsegv_ptr);

                // faults that are not close to the stack pointer, like a null
                // pointer dereference, are not reported as a stack overflow
                bool const stack_overflow = stk_ptr != nullptr &&
                    static_cast<size_t>(addr_delta) <
                        coroutine_stackoverflow_addr_epsilon;

                terminate_on_signal(signum, infoptr, stack_overflow);
            }
#endif
            ~ucontext_context_impl()
            {
                if (m_stack)
                    free_stack(m_stack, m_stack_size);
            }

            // Return the size of the reserved stack address space.
            constexpr std::ptrdiff_t get_stacksize() const noexcept
            {
                return m_stack_size;
            }

#if defined(HPX_HAVE_THREADS_GET_STACK_POINTER)
            std::ptrdiff_t get_available_stack_space() const noexcept
            {
                return get_stack_ptr() - reinterpret_cast<std::size_t>(m_stack);
            }
#else
            constexpr std::ptrdiff_t get_available_stack_space() const noexcept
            {
                return (std::numeric_limits<std::ptrdiff_t>::max)();
            }
#endif
            void reset_stack(bool direct_execution)
            {
                if (direct_execution)
                    return;

                if (m_stack)
                {
                    if (posix::reset_stack(m_stack,
                            static_cast<std::size_t>(m_stack_size),
                            m_stack_dirty))
                    {
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
                        increment_stack_unbind_count();
#endif
                    }
                }
            }

            // whether the stack waits for release_stack (unbind_on_reset=3)
            bool stack_dirty() const noexcept
            {
                return m_stack_dirty;
            }

            // advise a dirty stack; the coroutine must not be running (a rebind
            // clears the mark, so a suspended coroutine is never dirty)
            bool release_stack() noexcept
            {
                if (!m_stack_dirty)
                    return false;
                m_stack_dirty = false;
                if (m_stack &&
                    posix::release_stack(
                        m_stack, static_cast<std::size_t>(m_stack_size)))
                {
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
                    increment_stack_unbind_count();
#endif
                    return true;
                }
                return false;
            }

            void rebind_stack()
            {
                if (m_stack)
                {
                    // just reset the context stack pointer to its initial value at
                    // the stack start
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
                    increment_stack_recycle_count();
#endif
                    posix::rebind_dirty_stack(m_stack,
                        static_cast<std::size_t>(m_stack_size), m_stack_dirty);

                    [[maybe_unused]] int error = HPX_COROUTINE_MAKE_CONTEXT(
                        &m_ctx, m_stack, m_stack_size, funp_, this, nullptr);

                    HPX_ASSERT(error == 0);
                }
            }

#if defined(HPX_HAVE_COROUTINE_COUNTERS)
            using counter_type = std::atomic<std::int64_t>;

        private:
            static counter_type& get_stack_unbind_counter() noexcept
            {
                static counter_type counter(0);
                return counter;
            }

            static counter_type& get_stack_recycle_counter() noexcept
            {
                static counter_type counter(0);
                return counter;
            }

            static std::uint64_t increment_stack_unbind_count() noexcept
            {
                return ++get_stack_unbind_counter();
            }

            static std::uint64_t increment_stack_recycle_count() noexcept
            {
                return ++get_stack_recycle_counter();
            }

        public:
            static std::uint64_t get_stack_unbind_count(bool reset) noexcept
            {
                return util::get_and_reset_value(
                    get_stack_unbind_counter(), reset);
            }

            static std::uint64_t get_stack_recycle_count(bool reset) noexcept
            {
                return util::get_and_reset_value(
                    get_stack_recycle_counter(), reset);
            }
#endif

        private:
            // declare m_stack_size first so we can use it to initialize m_stack
            std::ptrdiff_t m_stack_size;
            void* m_stack;
            // set when the stack waits for release_stack (unbind_on_reset=3)
            bool m_stack_dirty = false;
            void (*funp_)(void*);

#if defined(HPX_HAVE_STACKOVERFLOW_DETECTION)
            struct sigaction action;
#endif
        };
    }    // namespace detail::posix
}    // namespace hpx::threads::coroutines

#else

// This #else clause is essentially unchanged from the original Google Summer of
// Code version of Boost.Coroutine, which comments: "Context swapping can be
// implemented on most posix systems lacking *context using the
// signaltstack+longjmp trick." This is in fact what the (highly portable) Pth
// library does, so if you encounter such a system, perhaps the best approach
// would be to twiddle the #if logic in this header to use the pth.h
// implementation above.

#error No context implementation for this POSIX system.

#endif
