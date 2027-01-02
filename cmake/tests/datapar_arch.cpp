//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// HPX_WITH_DATAPAR_ARCH=AUTO: prints the widest of the instruction sets
// HPX_WITH_DATAPAR_ARCH offers that the CPU running this program supports and
// that the operating system enables.
//
// x86: AVX512, AVX2, AVX, SSE4.2 or SSE2, none on a (32-bit) CPU without SSE2,
// which configuring then rejects. The AVX and AVX-512 registers are
// usable only if the operating system saves them on a context switch, which
// XGETBV reports. Each level asks for what the compiler may use with the flags
// HPX passes for it (for instance, MSVC's /arch:AVX2 also emits FMA, BMI and
// LZCNT instructions).
//
// AArch64: SVE<bits> with the vector length of this process if the CPU has
// SVE and the length is one -msve-vector-bits accepts (Linux only), NEON
// otherwise.
//
// RISC-V: RVV<bits> with the vector length of this machine if it has the vector
// extension 1.0, RVV0_7_1 if it has the version 0.7.1 (Linux only).

#include <iostream>
#include <string>

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) ||             \
    defined(_M_IX86)

#include <cstdint>

#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif

namespace {

    struct registers
    {
        std::uint32_t eax = 0, ebx = 0, ecx = 0, edx = 0;
    };

    registers cpuid(std::uint32_t leaf, std::uint32_t subleaf = 0)
    {
        registers r;
#if defined(_MSC_VER)
        int regs[4] = {};
        __cpuidex(regs, static_cast<int>(leaf), static_cast<int>(subleaf));
        r.eax = static_cast<std::uint32_t>(regs[0]);
        r.ebx = static_cast<std::uint32_t>(regs[1]);
        r.ecx = static_cast<std::uint32_t>(regs[2]);
        r.edx = static_cast<std::uint32_t>(regs[3]);
#else
        __cpuid_count(leaf, subleaf, r.eax, r.ebx, r.ecx, r.edx);
#endif
        return r;
    }

    // the state components the operating system saves (XCR0); call only if
    // CPUID reports OSXSAVE
    std::uint64_t xcr0()
    {
#if defined(_MSC_VER)
        return _xgetbv(0);
#else
        std::uint32_t eax = 0, edx = 0;
        __asm__ __volatile__("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
        return (static_cast<std::uint64_t>(edx) << 32) | eax;
#endif
    }

    constexpr bool bit(std::uint32_t value, int n)
    {
        return (value & (std::uint32_t(1) << n)) != 0;
    }

    std::string widest_instruction_set()
    {
        std::uint32_t const max_leaf = cpuid(0).eax;
        std::uint32_t const max_ext_leaf = cpuid(0x80000000U).eax;

        registers const l1 = max_leaf >= 1 ? cpuid(1) : registers{};
        registers const l7 = max_leaf >= 7 ? cpuid(7, 0) : registers{};
        registers const e1 =
            max_ext_leaf >= 0x80000001U ? cpuid(0x80000001U) : registers{};

        // XCR0: bit 1 SSE, 2 AVX (upper halves of the YMM registers), 5 to 7
        // AVX-512 (opmask registers, upper halves of ZMM0 to ZMM15, ZMM16 to
        // ZMM31)
        std::uint64_t const xcr = bit(l1.ecx, 27) ? xcr0() : 0;
        bool const os_avx = (xcr & 0x06) == 0x06;
        bool const os_avx512 = (xcr & 0xe6) == 0xe6;

        bool const sse2 = bit(l1.edx, 26);
        bool const sse42 = sse2 && bit(l1.ecx, 0) &&    // SSE3
            bit(l1.ecx, 9) &&                           // SSSE3
            bit(l1.ecx, 19) &&                          // SSE4.1
            bit(l1.ecx, 20) &&                          // SSE4.2
            bit(l1.ecx, 23);                            // POPCNT
        bool const avx = sse42 && os_avx && bit(l1.ecx, 28);
        bool const avx2 = avx && bit(l7.ebx, 5) &&    // AVX2
            bit(l1.ecx, 12) &&                        // FMA
            bit(l1.ecx, 29) &&                        // F16C
            bit(l1.ecx, 22) &&                        // MOVBE
            bit(l7.ebx, 3) &&                         // BMI1
            bit(l7.ebx, 8) &&                         // BMI2
            bit(e1.ecx, 5);                           // LZCNT
        bool const avx512 = avx2 && os_avx512 &&
            bit(l7.ebx, 16) &&    // AVX512F
            bit(l7.ebx, 17) &&    // AVX512DQ
            bit(l7.ebx, 28) &&    // AVX512CD
            bit(l7.ebx, 30) &&    // AVX512BW
            bit(l7.ebx, 31);      // AVX512VL

        if (avx512)
            return "AVX512";
        if (avx2)
            return "AVX2";
        if (avx)
            return "AVX";
        if (sse42)
            return "SSE4.2";
        if (sse2)
            return "SSE2";
        return "none";
    }
}    // namespace

#elif defined(__aarch64__) || defined(_M_ARM64)

#if defined(__linux__)
#include <sys/auxv.h>
#include <sys/prctl.h>
#endif

namespace {

    std::string widest_instruction_set()
    {
#if defined(__linux__)
        // the bit of SVE in AT_HWCAP and the prctl that reads the vector
        // length of this process (in bytes), in case the C library's headers
        // are older than the kernel's
        constexpr unsigned long hwcap_sve = 1UL << 22;
        constexpr int pr_sve_get_vl = 51;
        constexpr int pr_sve_vl_len_mask = 0xffff;

        if ((getauxval(AT_HWCAP) & hwcap_sve) != 0)
        {
            int const vl = prctl(pr_sve_get_vl, 0, 0, 0, 0);
            if (vl > 0)
            {
                int const bits = (vl & pr_sve_vl_len_mask) * 8;
                if (bits == 128 || bits == 256 || bits == 512 || bits == 1024 ||
                    bits == 2048)
                {
                    return "SVE" + std::to_string(bits);
                }
            }
        }
#endif
        return "NEON";
    }
}    // namespace

#elif defined(__riscv) && __riscv_xlen == 64

#if defined(__linux__)
#include <sys/auxv.h>
#endif

namespace {

    std::string widest_instruction_set()
    {
#if defined(__linux__)
        // the bit of the vector extension in AT_HWCAP, one for each letter
        constexpr unsigned long hwcap_v = 1UL << ('v' - 'a');

        if ((getauxval(AT_HWCAP) & hwcap_v) != 0)
        {
            // the CSR vlenb, the length of a vector register in bytes (by its
            // number, for compilers that don't target the vector extension)
            unsigned long vlenb = 0;
            __asm__ volatile("csrr %0, 0xc22" : "=r"(vlenb));

            // CPUs with the version 0.7.1 set that bit as well. Its
            // instructions differ from those of 1.0, apart from some like
            // vsetvl (here by its encoding, for the same reason as above).
            // 0.7.1 doesn't support the vector type used, as bit 6 (tail
            // agnostic in 1.0) has another meaning there: no lanes then.
            unsigned long const vtype = 1UL << 6;
            unsigned long lanes = 0;
            __asm__ volatile(".insn r 0x57, 0x7, 0x40, %0, %1, %2"
                : "=r"(lanes)
                : "r"(vlenb), "r"(vtype));
            if (lanes != 0)
                return "RVV" + std::to_string(vlenb * 8);
            if (vlenb == 16)
                return "RVV0_7_1";
        }
#endif
        return "none";
    }
}    // namespace

#else
#error "HPX_WITH_DATAPAR_ARCH=AUTO supports x86, AArch64 and RISC-V only"
#endif

int main()
{
    std::cout << widest_instruction_set();
    return 0;
}
