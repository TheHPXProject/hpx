//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// test for availability of the C++26 std::simd (<simd>) with the API the
// datapar backend STD_SIMD uses; libstdc++ doesn't define __cpp_lib_simd yet

#include <simd>

int main()
{
    using V = std::simd::vec<int>;
    using V4 = std::simd::vec<int, 4>;

    alignas(std::simd::alignment_v<V>) int arr[64] = {1, 2, 3};

    V v = std::simd::unchecked_load<V>(
        arr, V::size(), std::simd::flag_aligned | std::simd::flag_convert);
    V4 v4([](auto i) { return static_cast<int>(i); });
    V::mask_type m = v > V(1);

    v = std::simd::select(m, v, (std::simd::min) (v, V(2)));
    std::simd::unchecked_store(v, arr, V::size(), std::simd::flag_aligned);

    int r = std::simd::reduce(v4) + std::simd::reduce_count(m) +
        static_cast<int>(std::simd::any_of(m) && !std::simd::all_of(m));
    if (std::simd::any_of(m))
        r += std::simd::reduce_min_index(m);
    return r == v4[0] ? 0 : 1;
}
