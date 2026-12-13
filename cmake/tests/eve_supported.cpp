//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Whether EVE supports the target, for the default datapar backend: EVE knows
// its instruction set (otherwise eve::current_api is eve::undefined_simd_ and
// EVE only emulates its packs), and, where the test runs, the CPU running it
// has the instruction set EVE was compiled for. When cross-compiling only
// the first is checked, at compile time.

#include <eve/eve.hpp>
// (eve::is_supported, after eve/eve.hpp, which it needs)
#include <eve/arch/detection.hpp>

#include <type_traits>

#if defined(HPX_EVE_SUPPORTED_COMPILE_ONLY)
// cross-compiling: the target's machine can't be asked, only the compiler
static_assert(!std::is_same_v<eve::current_api_type, eve::undefined_simd_>,
    "EVE knows no instruction set for this target");
#endif

int main()
{
    if constexpr (std::is_same_v<eve::current_api_type, eve::undefined_simd_>)
    {
        return 1;
    }
    else
    {
        return eve::is_supported(eve::current_api) ? 0 : 2;
    }
}
