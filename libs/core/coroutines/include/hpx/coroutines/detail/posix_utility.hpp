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
    // 3: MADV_FREE, but not when the thread ends: the stack is only marked,
    //    and the scheduler releases it when a worker thread is idle
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern int unbind_on_reset;

    // How many bytes at the top of a recycled mmap'd stack are never advised
    // (hpx.stacks.keep_resident), rounded up to whole pages; at least one
    // page. The watermark sits at the bottom of this part, so a thread that
    // stays within it costs nothing when it is recycled, and a deeper thread
    // has only the pages below it advised. Other pages can stay resident as
    // well: with mode 0, with MADV_FREE until the kernel reclaims them, and
    // when no advice happens or it fails. 0 (the default) keeps one page, as
    // before this setting existed.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern std::size_t keep_resident;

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

#if defined(MADV_NOHUGEPAGE)
        // Keep transparent huge pages off thread stacks. A thread touches a
        // few KB at the top of its stack, a huge page makes 2 MB resident.
        // Without guard pages the stacks of a process merge into a few large
        // mappings, and with THP set to 'always' the kernel then backs them
        // with huge pages: at the first fault for large and huge stacks, and
        // through khugepaged later for small ones, which can also make the
        // released part of a recycled stack resident again. The flag is the
        // same on every stack, so the mappings still merge. If the call fails
        // the stack just stays eligible for huge pages, as before.
        ::madvise(real_stack, size, MADV_NOHUGEPAGE);
#endif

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

    // The offset in bytes, from the low end of the stack, of the bottom of the
    // part that is never advised (see keep_resident). Everything below it may
    // be advised. The watermark is the word at this offset. The result is 0
    // when the whole stack is kept.
    inline std::size_t resident_offset(std::size_t size) noexcept
    {
        std::size_t const page = hpx::util::hardware::page_size();

        // A request for at least the whole stack keeps all of it; checked
        // before the rounding below, which would overflow for values close
        // to the largest std::size_t.
        if (keep_resident >= size)
            return 0;

        // Round up to whole pages, and keep at least the first page: it is
        // initialized when the stack is created and must stay resident.
        std::size_t keep = (keep_resident + page - 1) / page * page;
        if (keep < page)
            keep = page;

        // Keep the watermark word aligned (the stack size need not be a
        // multiple of the page size).
        return size > keep ? (size - keep) / sizeof(void*) * sizeof(void*) : 0;
    }

    // The number of bytes at the low end of the stack that may be advised:
    // the part below the resident part, rounded down to whole pages. madvise
    // rounds the length up to whole pages, which would reach into the
    // resident part for a stack size that is not a multiple of the page size.
    // 0 when the whole stack is kept.
    inline std::size_t advise_size(std::size_t size) noexcept
    {
        std::size_t const page = hpx::util::hardware::page_size();
        return resident_offset(size) / page * page;
    }

    inline void* const* watermark_address(
        void* stack, std::size_t size) noexcept
    {
        // resident_offset() is a multiple of the word size; step in words
        std::size_t const words = resident_offset(size) / sizeof(void*);
        return static_cast<void* const*>(stack) + words;
    }

    inline void watermark_stack(void* stack, std::size_t size) noexcept
    {
        HPX_ASSERT(size > hpx::util::hardware::page_size());

        // Fill the word at the bottom of the resident part with a pattern a
        // thread is unlikely to write. A thread that writes over it went
        // deeper than the resident part.
        *const_cast<void**>(watermark_address(stack, size)) =
            reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
    }

    // Called when a thread on the stack has ended. In mode 3 a stack whose
    // thread went below the resident part is only marked as dirty (and its
    // watermark restored); release_stack advises it later. dirty is the mark,
    // kept by the context that owns the stack.
    inline bool reset_stack(void* stack, std::size_t size, bool& dirty) noexcept
    {
        // The coroutine must have exited; advice and watermark restoration
        // must run on its caller's stack, after all destructor-induced yields.
        void** watermark = const_cast<void**>(watermark_address(stack, size));

        // If the watermark has been overwritten, then we've gone past the
        // resident part (by default the first page). Note that a thread that
        // skips the watermark word (a large array it never writes in full)
        // is not detected; its pages then stay resident until a later thread
        // writes the word.
        if ((reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull)) != *watermark)
        {
            // Never advise the resident part, which includes the first page;
            // that page is initialized only when the stack is created. Prefer
            // MADV_FREE over MADV_DONTNEED: the latter forces immediate TLB
            // shootdowns and dominates cost for recursive fork-join workloads
            // (see #6793).
            //
            // Security note: mode 2 uses MADV_DONTNEED. On Linux that
            // zero-fills anonymous pages on the next fault; FreeBSD only
            // lowers page priority and may retain prior contents. Mode 1
            // (MADV_FREE) may also leave prior stack contents readable
            // until reclaim; mode 0 never discards them. HPX does not scrub
            // stacks here -- that would defeat the TLB win. Even on Linux,
            // mode 2 excludes the resident part (keep_resident, at least the
            // top page), skips clean watermarks, and can
            // fail. Do not rely on any recycling mode to scrub secrets.
            std::size_t const length = advise_size(size);
            bool advised = false;
            if (length == 0)
            {
                // The whole stack is kept (keep_resident >= its size), so
                // there is nothing to advise, now or (mode 3) later.
                *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
            }
            else if (unbind_on_reset == 3)
            {
                // Mark the stack for release_stack, which an idle worker
                // calls; restore the watermark so that the next thread's
                // exit can tell again whether it went deep.
                dirty = true;
                *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
            }
            else if (unbind_on_reset == 2)
            {
                // Mode 2 provides zero-fill only where the platform
                // contract guarantees it (Linux). If advice fails (e.g.
                // locked pages), leave the watermark dirty so a later
                // reset_stack can retry; restoring it here would
                // permanently skip a successful scrub where available.
                if (::madvise(stack, length, MADV_DONTNEED) == 0)
                {
                    advised = true;
                    *watermark = reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull);
                }
            }
#if defined(MADV_FREE)
            else if (unbind_on_reset == 1)
            {
                if (::madvise(stack, length, MADV_FREE) == 0)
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

    // Release a stack that reset_stack marked as dirty (mode 3): clear the
    // mark and advise the part below the resident part with MADV_FREE.
    // Returns whether it was advised; the mark is cleared even if madvise
    // fails, so that a stack that can't be advised isn't tried again and
    // again. Called by the scheduler for a pooled thread object, never for a
    // running one (rebind_dirty_stack clears the mark of a reused stack).
    inline bool release_stack(
        void* stack, std::size_t size, bool& dirty) noexcept
    {
        if (!dirty)
            return false;
        dirty = false;

        // keep_resident may have grown since the stack was marked
        std::size_t const length = advise_size(size);
        if (length == 0)
            return false;
#if defined(MADV_FREE)
        return ::madvise(stack, length, MADV_FREE) == 0;
#else
        return false;
#endif
    }

    // A stack marked as dirty (mode 3) goes to a new thread before it was
    // released. Clear the mark: the new thread's frames live on this stack
    // from now on, and a release must not advise them while the thread is
    // suspended. Overwrite the watermark instead, so that the new thread's
    // exit finds the stack deep and marks it again: the pages the previous
    // thread wrote are released then, together with the new thread's.
    inline void rebind_dirty_stack(
        void* stack, std::size_t size, bool& dirty) noexcept
    {
        if (!dirty)
            return;
        dirty = false;
        *const_cast<void**>(watermark_address(stack, size)) = nullptr;
    }

    inline void free_stack(void* stack, std::size_t size) noexcept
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

    constexpr void watermark_stack(void*, std::size_t) noexcept {}    // no-op

    // stacks are never advised, nor marked as dirty, here
    constexpr bool reset_stack(void*, std::size_t, bool&) noexcept
    {
        return false;
    }

    constexpr bool release_stack(void*, std::size_t, bool&) noexcept
    {
        return false;
    }

    constexpr void rebind_dirty_stack(void*, std::size_t, bool&) noexcept {}

    inline void free_stack(void* stack, std::size_t /* size */) noexcept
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

        splitter(int first_, int second_) noexcept
        {
            int_[0] = first_;
            int_[1] = second_;
        }

        int first() noexcept
        {
            return int_[0];
        }

        int second() noexcept
        {
            return int_[1];
        }

        splitter(T* ptr_) noexcept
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
