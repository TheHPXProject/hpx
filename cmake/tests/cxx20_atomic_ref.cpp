//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This tests whether std::atomic_ref is supported (libc++ has it from
// version 19 on)

#include <atomic>

static_assert(std::atomic_ref<unsigned char>::required_alignment >= 1);

int main()
{
    unsigned char c = 0;
    std::atomic_ref<unsigned char> r(c);
    unsigned char expected = 0;
    r.compare_exchange_strong(
        expected, 1, std::memory_order_acquire, std::memory_order_acquire);
    r.store(2, std::memory_order_release);
    return r.load(std::memory_order_acquire) == 2 ? 0 : 1;
}
