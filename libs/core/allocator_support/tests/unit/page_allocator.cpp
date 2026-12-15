//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

struct three_pointers
{
    void* a = nullptr;
    void* b = nullptr;
    void* c = nullptr;
};

bool on_page_boundary(void const* p)
{
    return reinterpret_cast<std::uintptr_t>(p) % hpx::util::memory_page_size ==
        0;
}

void test_allocation_size()
{
    using allocator = hpx::util::page_allocator<three_pointers>;
    std::size_t const page = hpx::util::memory_page_size;

    HPX_TEST_EQ(allocator::allocation_size(1), page);
    HPX_TEST_EQ(
        allocator::allocation_size(page / sizeof(three_pointers)), page);
    HPX_TEST_EQ(allocator::allocation_size(page / sizeof(three_pointers) + 1),
        2 * page);
}

void test_allocate()
{
    hpx::util::page_allocator<three_pointers> alloc;
    for (std::size_t n : {1, 20, 171, 172, 1000})
    {
        three_pointers* p = alloc.allocate(n);
        HPX_TEST(p != nullptr);
        HPX_TEST(on_page_boundary(p));
        alloc.deallocate(p, n);
    }
}

void test_vector()
{
    std::vector<three_pointers, hpx::util::page_allocator<three_pointers>> v(
        20);
    HPX_TEST(on_page_boundary(v.data()));

    // two small buffers never share a page
    std::vector<char, hpx::util::page_allocator<char>> w(1);
    HPX_TEST(on_page_boundary(w.data()));
    HPX_TEST(static_cast<void const*>(w.data()) != v.data());

    v.resize(1000);
    HPX_TEST(on_page_boundary(v.data()));

    // rebinding gives an equal allocator
    hpx::util::page_allocator<char> const rebound(v.get_allocator());
    HPX_TEST(rebound == v.get_allocator());
}

int main()
{
    test_allocation_size();
    test_allocate();
    test_vector();

    return hpx::util::report_errors();
}
