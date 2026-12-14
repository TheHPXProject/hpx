//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This tests whether the compiler has the __atomic builtins (gcc and clang)
// hpx::atomic_ref uses where std::atomic_ref is missing

#include <cstdint>

// the builtins must compile to lock-free instructions (no calls into
// libatomic, which isn't linked) for the sizes hpx::atomic_ref supports
static_assert(__atomic_always_lock_free(1, 0));
static_assert(__atomic_always_lock_free(8, 0));

int main()
{
    unsigned char c = 0;
    unsigned char expected = 0;
    __atomic_compare_exchange_n(
        &c, &expected, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE);
    __atomic_store_n(&c, 2, __ATOMIC_RELEASE);

    alignas(8) std::uint64_t w = 0;
    std::uint64_t old = __atomic_fetch_or(&w, 4, __ATOMIC_RELAXED);
    std::uint64_t desired = 8;
    __atomic_exchange(&w, &desired, &old, __ATOMIC_SEQ_CST);

    return __atomic_load_n(&c, __ATOMIC_ACQUIRE) == 2 &&
            __atomic_load_n(&w, __ATOMIC_ACQUIRE) == 8 ?
        0 :
        1;
}
