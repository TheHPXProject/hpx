//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Whether EVE supports the target, for the default datapar backend: EVE has
// the API HPX uses, it knows its instruction set (otherwise eve::current_api
// is eve::undefined_simd_ and EVE only emulates its packs), and, where the
// test runs, the CPU running it has the instruction set EVE was compiled for.
// When cross-compiling only the first two are checked, at compile time.

#include <eve/eve.hpp>
// (eve::is_supported, after eve/eve.hpp, which it needs)
#include <eve/arch/detection.hpp>

#include <type_traits>

// the width API HPX's EVE packs use (see vector_pack_type.hpp): an EVE
// without it (older releases have no eve::width_type) fails to compile here,
// and the backend is NONE
using hpx_eve_probe_pack = eve::wide<float, static_cast<eve::width_type>(4)>;
static_assert(sizeof(hpx_eve_probe_pack) != 0);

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
