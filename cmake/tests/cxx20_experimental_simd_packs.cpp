//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Whether the native packs of std::experimental::simd use the vector unit of
// the target, for the default datapar backend: where the standard library
// doesn't support it (libstdc++ on RISC-V) they have a single lane, and some
// versions of libstdc++ don't compile with Clang for AVX-512.

#include <experimental/simd>

// With Clang, where() of libstdc++ 12 assigns the wrong lanes for AVX-512. (Other
// versions of libstdc++ work or don't compile.)
#if defined(__clang__) && defined(__AVX512F__) && defined(_GLIBCXX_RELEASE) && \
    _GLIBCXX_RELEASE == 12
#error "std::experimental::simd of libstdc++ 12 is broken for Clang and AVX-512"
#endif

static_assert(std::experimental::native_simd<float>::size() > 1,
    "std::experimental::simd has no vector packs for this target");

template <typename Pack>
bool test_select(Pack x, Pack y)
{
    auto const mask = x < y;
    where(mask, y) = x;
    where(!mask, x) = y;
    return all_of(x == y);
}

template <typename T>
bool test_packs()
{
    return test_select(std::experimental::native_simd<T>(T(1)),
               std::experimental::native_simd<T>(T(2))) &&
        test_select(std::experimental::fixed_size_simd<T, 8>(T(1)),
            std::experimental::fixed_size_simd<T, 8>(T(2)));
}

int main()
{
    bool const result = test_packs<signed char>() && test_packs<short>() &&
        test_packs<int>() && test_packs<unsigned long>() &&
        test_packs<float>() && test_packs<double>();
    return result ? 0 : 1;
}
