//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Prints the vector length in bits of the RISC-V machine running this. It
// fails where the machine has no vector extension or an older version of it
// than 1.0.

#include <riscv_vector.h>
#include <sys/auxv.h>

#include <cstddef>
#include <iostream>

int main()
{
    // the bit of the vector extension in AT_HWCAP, one for each letter
    constexpr unsigned long hwcap_v = 1UL << ('v' - 'a');
    if ((getauxval(AT_HWCAP) & hwcap_v) == 0)
        return 1;

    // an instruction that the versions before 1.0 don't have
    std::size_t lanes = 0;
    __asm__ volatile("vsetivli %0, 1, e8, m1, ta, ma" : "=r"(lanes));
    if (lanes != 1)
        return 2;

    std::cout << __riscv_vsetvlmax_e8m1() * 8;
    return 0;
}
