//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks that an mmap'd coroutine stack has a guard of one page as sysconf
// reports it, right below the requested size, and that recycling a used stack
// discards everything but its top page. EXEC_PAGESIZE is a different value on
// arm64 (65536) and ppc64le (4096) whenever the kernel's page size differs.

#include <hpx/config.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/testing.hpp>

#if defined(__linux__) && defined(HPX_HAVE_THREAD_STACK_MMAP) &&               \
    defined(HPX_HAVE_THREAD_GUARD_PAGE)

#include <sys/mman.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>

namespace {

    namespace posix = hpx::threads::coroutines::detail::posix;

    std::size_t const page = static_cast<std::size_t>(::sysconf(_SC_PAGESIZE));

    struct mapping
    {
        std::uintptr_t begin = 0;
        std::uintptr_t end = 0;
        std::string perms;
    };

    // The line of /proc/self/maps that contains addr.
    mapping find_mapping(std::uintptr_t addr)
    {
        std::ifstream maps("/proc/self/maps");
        std::string line;
        while (std::getline(maps, line))
        {
            std::istringstream in(line);
            mapping m;
            char dash = 0;
            in >> std::hex >> m.begin >> dash >> m.end >> m.perms;
            if (m.begin <= addr && addr < m.end)
                return m;
        }
        return {};
    }

    void test_guard_page(std::size_t size)
    {
        void* stack = posix::alloc_stack(size);
        auto const bottom = reinterpret_cast<std::uintptr_t>(stack);
        HPX_TEST_EQ(bottom % page, std::uintptr_t(0));

        // The guard is its own line unless a PROT_NONE mapping with the same
        // flags happens to sit right below it, which mmap does not produce.
        mapping const guard = find_mapping(bottom - 1);
        HPX_TEST_EQ(guard.perms.substr(0, 3), std::string("---"));
        HPX_TEST_EQ(guard.end, bottom);
        HPX_TEST_EQ(guard.end - guard.begin, std::uintptr_t(page));

        HPX_TEST_EQ(find_mapping(bottom).perms.substr(0, 2), std::string("rw"));
        HPX_TEST_EQ(find_mapping(bottom + size - 1).perms.substr(0, 2),
            std::string("rw"));

        posix::free_stack(stack, size);
    }

    void test_reset(std::size_t size)
    {
        void* stack = posix::alloc_stack(size);
        posix::watermark_stack(stack, size);

        // Use the whole stack, which also overwrites the watermark.
        auto* bytes = static_cast<unsigned char*>(stack);
        std::memset(bytes, 0xab, size);

        // Mode 2 is MADV_DONTNEED, after which Linux reads the pages as zero.
        int const old_mode = posix::unbind_on_reset;
        posix::unbind_on_reset = 2;
        HPX_TEST(posix::reset_stack(stack, size));
        posix::unbind_on_reset = old_mode;

        std::size_t const top = size - page;
        std::size_t const advised = top / page * page;
        HPX_TEST_LT(std::size_t(0), advised);

        std::size_t nonzero = 0;
        for (std::size_t i = 0; i != advised; ++i)
            nonzero += bytes[i] != 0;
        HPX_TEST_EQ(nonzero, std::size_t(0));

        // The top page is kept; its first word is the restored watermark.
        std::size_t changed = 0;
        for (std::size_t i = top + sizeof(void*); i != size; ++i)
            changed += bytes[i] != 0xab;
        HPX_TEST_EQ(changed, std::size_t(0));

        posix::free_stack(stack, size);
    }

    // true if the page that holds addr is resident
    bool resident(void const* addr)
    {
        auto const begin = reinterpret_cast<std::uintptr_t>(addr) / page * page;
        unsigned char vec = 0;
        HPX_TEST_EQ(::mincore(reinterpret_cast<void*>(begin), page, &vec), 0);
        return (vec & 1) != 0;
    }

    // Mode 1 with 4 pages to keep: a stack is advised the first time its
    // thread goes past the first page and every time it goes below the kept
    // pages, and only then
    void test_keep_pages(std::size_t size)
    {
        void* stack = posix::alloc_stack(size);
        posix::watermark_stack(stack, size);
        auto* bytes = static_cast<unsigned char*>(stack);

        int const old_mode = posix::unbind_on_reset;
        std::size_t const old_keep_pages = posix::unbind_keep_pages;
        posix::unbind_on_reset = 1;
        posix::unbind_keep_pages = 4;

        // no whole page is left below the 4 kept pages
        bool const covered = 4 >= size / page;
        std::size_t const deep = covered ? 0 : size - 4 * page;

        // a thread that stays in the first page touches no other page
        bytes[size - 1] = 0xab;
        HPX_TEST(!posix::reset_stack(stack, size));
        if (!covered)
        {
            HPX_TEST(!resident(bytes + deep));
        }

        // the first time past the first page: the second page and the first
        // word of the first page, where its watermark is
        std::memset(bytes + size - 2 * page, 0xab, page + sizeof(void*));
        HPX_TEST_EQ(posix::reset_stack(stack, size), !covered);

        // past the first page again, in the kept pages
        std::memset(bytes + size - 2 * page, 0xab, page + sizeof(void*));
        HPX_TEST(!posix::reset_stack(stack, size));

        // the whole stack
        std::memset(bytes, 0xab, size);
        HPX_TEST_EQ(posix::reset_stack(stack, size), !covered);
        if (!covered)
        {
            // the deep watermark is set again, its page was not advised
            void* deep_word = nullptr;
            std::memcpy(&deep_word, bytes + deep, sizeof(void*));
            HPX_TEST(
                deep_word == reinterpret_cast<void*>(0xDEADBEEFDEADBEEFull));
        }

        // in the kept pages again
        std::memset(bytes + size - 2 * page, 0xab, page + sizeof(void*));
        HPX_TEST(!posix::reset_stack(stack, size));

        posix::unbind_keep_pages = old_keep_pages;
        posix::unbind_on_reset = old_mode;
        posix::free_stack(stack, size);
    }
}    // namespace

int main()
{
    bool const old_guard_pages = posix::use_guard_pages;
    posix::use_guard_pages = true;

    // A stack size that is not a whole number of pages is allowed by the
    // generic and ucontext contexts.
    for (std::size_t size :
        {2 * page, 4 * page + page / 2, 16 * page, 16 * page + page / 2})
    {
        test_guard_page(size);
        test_reset(size);
#if defined(MADV_FREE)
        test_keep_pages(size);
#endif
    }

    posix::use_guard_pages = old_guard_pages;
    return hpx::util::report_errors();
}

#else

int main()
{
    return hpx::util::report_errors();
}

#endif
