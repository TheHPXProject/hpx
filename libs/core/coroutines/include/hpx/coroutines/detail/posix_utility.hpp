//  Copyright (c) 2006, Giovanni P. Deretta
//  Copyright (c) 2011, Bryce Adelstein-Lelbach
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

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/hardware.hpp>

// include unistd.h conditionally to check for POSIX version. Not all OSs have the
// unistd header...
#if defined(HPX_HAVE_UNISTD_H)
#include <unistd.h>
#endif

#if defined(_POSIX_VERSION)
/**
 * Most of these utilities are really pure C++, but they are useful
 * only on posix systems.
 */
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <stdexcept>
#endif

#if defined(_POSIX_MAPPED_FILES) && _POSIX_MAPPED_FILES > 0
#include <errno.h>
#include <sys/mman.h>
#include <sys/param.h>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <stdexcept>
#endif
#endif

/**
 * Stack allocation routines and trampolines for setcontext
 */
namespace hpx::threads::coroutines::detail::posix {

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern bool use_guard_pages;

    // Controls madvise advice applied when recycling mmap'd stacks.
    // 0: never advise (keep pages resident)
    // 1: MADV_FREE when available, otherwise keep resident (default)
    // 2: MADV_DONTNEED (legacy; can cause cross-CPU TLB shootdowns)
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern int unbind_on_reset;

    // In mode 1, the bytes at the top of a recycled stack that are never
    // advised (rounded up to whole pages, at least one page; 0x4000 by
    // default). A thread that stayed in them leaves the stack without a
    // madvise call. See hpx.stacks.unbind_keep_size.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern std::size_t unbind_keep_size;

#if defined(_POSIX_MAPPED_FILES) && _POSIX_MAPPED_FILES > 0
    // An alternate signal stack of at least size bytes (rounded up to whole
    // pages, the rounded size is stored back), with a PROT_NONE guard page
    // below it: a handler that runs past the end faults instead of writing
    // into the memory below. Returns nullptr if it can't be mapped.
    inline void* alloc_signal_stack(std::size_t& size) noexcept
    {
        std::size_t const page = hpx::util::hardware::page_size();
        size = (size + page - 1) / page * page;

        int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#if defined(MAP_STACK)
        flags |= MAP_STACK;
#endif
        void* base =
            ::mmap(nullptr, size + page, PROT_READ | PROT_WRITE, flags, -1, 0);
        if (base == MAP_FAILED)
            return nullptr;

        if (::mprotect(base, page, PROT_NONE) != 0)
        {
            ::munmap(base, size + page);
            return nullptr;
        }
        return static_cast<char*>(base) + page;
    }

    inline void free_signal_stack(void* stack, std::size_t size) noexcept
    {
        std::size_t const page = hpx::util::hardware::page_size();
        ::munmap(static_cast<char*>(stack) - page, size + page);
    }
#endif

#if defined(HPX_HAVE_THREAD_STACK_MMAP) && defined(_POSIX_MAPPED_FILES) &&     \
    _POSIX_MAPPED_FILES > 0

    inline void* alloc_stack(std::size_t size)
    {
#if defined(HPX_HAVE_THREAD_GUARD_PAGE)
        std::size_t const page = hpx::util::hardware::page_size();
        if (use_guard_pages)
        {
            size += page;
        }
#endif
        void* real_stack = ::mmap(nullptr, size, PROT_READ | PROT_WRITE,
#if defined(__APPLE__)
            MAP_PRIVATE | MAP_ANON | MAP_NORESERVE,
#elif defined(__FreeBSD__)
            MAP_PRIVATE | MAP_ANON,
#else
            MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
#endif
            -1, 0);

        if (real_stack == MAP_FAILED)
        {
            char const* error_message =
                "mmap() failed to allocate thread stack";
            if (ENOMEM == errno && use_guard_pages)
            {
                error_message = "mmap() failed to allocate thread stack due to "
                                " insufficient resources, increase "
                                "/proc/sys/vm/max_map_count or add "
                                "--hpx:ini=hpx.stacks.use_guard_pages=0 to the "
                                "command line";
            }
            throw std::runtime_error(error_message);
        }

#if defined(HPX_HAVE_THREAD_GUARD_PAGE)
        if (use_guard_pages)
        {
            // Set the guard page.
            ::mprotect(real_stack, page, PROT_NONE);

            void** stack =
                static_cast<void**>(real_stack) + (page / sizeof(void*));
            return reinterpret_cast<void*>(stack);
        }
        return real_stack;
#else
        return real_stack;
#endif
    }

    inline void watermark_stack(void* stack, std::size_t size)
    {
        std::size_t const page = hpx::util::hardware::page_size();
        HPX_ASSERT(size > page);

        // Fill the bottom 8 bytes of the first page with 1s.
        void** watermark =
            static_cast<void**>(stack) + ((size - page) / sizeof(void*));
        *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
    }

    inline bool reset_stack(void* stack, std::size_t size)
    {
        // The coroutine must have exited; advice and watermark restoration
        // must run on its caller's stack, after all destructor-induced yields.
        std::size_t const page = hpx::util::hardware::page_size();
        void** watermark =
            static_cast<void**>(stack) + ((size - page) / sizeof(void*));

        // If the watermark has been overwritten, then we've gone past the
        // first page.
        if ((reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull)) != *watermark)
        {
#if defined(MADV_FREE)
            // Mode 1 with more than one page to keep: a second watermark at
            // the bottom of the kept pages shows if the thread went below
            // them. It is set only after a stack went past its first page
            // (here), so threads that stay in the first page never touch
            // another page for it. Like the first-page watermark, a frame can
            // straddle this word without writing it; the worst case is that
            // lower pages stay resident until a later thread overwrites it.
            if (unbind_on_reset == 1 && unbind_keep_size > page)
            {
                // rounded up to whole pages and compared in pages, so that a
                // large value can't overflow
                std::size_t const keep_pages =
                    (unbind_keep_size - 1) / page + 1;
                if (keep_pages >= size / page)
                {
                    // no whole page is left below the kept pages
                    *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
                    return false;
                }

                std::size_t const keep = keep_pages * page;
                void** const deep_watermark = static_cast<void**>(stack) +
                    ((size - keep) / sizeof(void*));
                bool advised = false;
                if (reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull) !=
                    *deep_watermark)
                {
                    // The thread went below the kept pages, or this is the
                    // first time it went past the first page. The advised
                    // pages end below the page of the deep watermark (see
                    // the rounding below).
                    advised = ::madvise(stack, (size - keep) / page * page,
                                  MADV_FREE) == 0;
                    *deep_watermark =
                        reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
                }
                *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
                return advised;
            }
#endif

            // Never advise the first page; it is initialized only when the
            // stack is created. Prefer MADV_FREE over MADV_DONTNEED: the
            // latter forces immediate TLB shootdowns and dominates cost for
            // recursive fork-join workloads (see #6793).
            //
            // Security note: mode 2 uses MADV_DONTNEED. On Linux that
            // zero-fills anonymous pages on the next fault; FreeBSD only
            // lowers page priority and may retain prior contents. Mode 1
            // (MADV_FREE) may also leave prior stack contents readable
            // until reclaim; mode 0 never discards them. HPX does not scrub
            // stacks here -- that would defeat the TLB win. Even on Linux,
            // mode 2 excludes the top page, skips clean watermarks, and can
            // fail. Do not rely on any recycling mode to scrub secrets.
            //
            // madvise rounds the length up to whole pages, which would reach
            // into the top page for a stack size that is not a multiple of
            // the page size, so it is rounded down here.
            std::size_t const advise_size = (size - page) / page * page;
            bool advised = false;
            if (unbind_on_reset == 2)
            {
                // Mode 2 provides zero-fill only where the platform
                // contract guarantees it (Linux). If advice fails (e.g.
                // locked pages), leave the watermark dirty so a later
                // reset_stack can retry; restoring it here would
                // permanently skip a successful scrub where available.
                if (::madvise(stack, advise_size, MADV_DONTNEED) == 0)
                {
                    advised = true;
                    *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
                }
            }
#if defined(MADV_FREE)
            else if (unbind_on_reset == 1)
            {
                if (::madvise(stack, advise_size, MADV_FREE) == 0)
                {
                    advised = true;
                }
                // Mode 1 does not promise zero-fill; always restore the
                // watermark so shallow recycles do not remadvise every time.
                *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
            }
#endif
            else
            {
                // Mode 0, or mode 1 without MADV_FREE: leave pages resident.
                *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
            }

            return advised;
        }

        return false;
    }

    inline void free_stack(void* stack, std::size_t size)
    {
#if defined(HPX_HAVE_THREAD_GUARD_PAGE)
        if (use_guard_pages)
        {
            std::size_t const page = hpx::util::hardware::page_size();
            void** real_stack =
                static_cast<void**>(stack) - (page / sizeof(void*));
            ::munmap(reinterpret_cast<void*>(real_stack), size + page);
        }
        else
        {
            ::munmap(stack, size);
        }
#else
        ::munmap(stack, size);
#endif
    }

#else
    // non-mmap()

    //this should be a fine default.
    static constexpr std::size_t const stack_alignment = sizeof(void*) > 16 ?
        sizeof(void*) :
        16;

    struct stack_aligner
    {
        alignas(stack_alignment) char dummy[stack_alignment];
    };

    /**
     * Stack allocator and deleter functions.
     * Better implementations are possible using
     * mmap (might be required on some systems) and/or
     * using a pooling allocator.
     * NOTE: the SuSv3 documentation explicitly allows
     * the use of malloc to allocate stacks for makecontext.
     * We use new/delete for guaranteed alignment.
     */
    inline void* alloc_stack(std::size_t size)
    {
        return new stack_aligner[size / sizeof(stack_aligner)];
    }

    inline void watermark_stack(void* stack, std::size_t size) {}    // no-op

    inline bool reset_stack(void* stack, std::size_t size)
    {
        return false;
    }

    inline void free_stack(void* stack, std::size_t size)
    {
        delete[] static_cast<stack_aligner*>(stack);
    }

#endif    // non-mmap() implementation of alloc_stack()/free_stack()

    /**
     * The splitter is needed for 64 bit systems.
     * @note The current implementation does NOT use
     * (for debug reasons).
     * Thus it is not 64 bit clean.
     * Use it for 64 bits systems.
     */
    template <typename T>
    union splitter
    {
        int int_[2];
        T* ptr;

        splitter(int first_, int second_)
        {
            int_[0] = first_;
            int_[1] = second_;
        }

        int first()
        {
            return int_[0];
        }

        int second()
        {
            return int_[1];
        }

        splitter(T* ptr_)
          : ptr(ptr_)
        {
        }

        void operator()()
        {
            (*ptr)();
        }
    };

    template <typename T>
    inline void trampoline_split(int first, int second)
    {
        splitter<T> split(first, second);
        split();
    }

    template <typename T>
    inline void trampoline(void* fun)
    {
        (*static_cast<T*>(fun))();
    }
}    // namespace hpx::threads::coroutines::detail::posix

#else
#error This header can only be included when compiling for posix systems.
#endif
