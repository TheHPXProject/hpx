//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// test for availability of std experimental simd (C++20)

#include <experimental/simd>

#include <functional>

// With Clang, where() of libstdc++ 12 assigns the wrong lanes for AVX-512. (Other
// versions of libstdc++ work or don't compile.)
#if defined(__clang__) && defined(__AVX512F__) && defined(_GLIBCXX_RELEASE) && \
    _GLIBCXX_RELEASE == 12
#error "std::experimental::simd of libstdc++ 12 is broken for Clang and AVX-512"
#endif

// The operations HPX needs: some standard libraries have the header without
// all of them.
template <typename Pack>
bool test_operations(Pack const& x, Pack const& y)
{
    using value_type = typename Pack::value_type;

    Pack const sum = x + y * x - y;
    auto const mask = sum < x || !(x == y);

    Pack selected = y;
    where(mask, selected) = (std::experimental::min) (x, y);
    where(!mask, selected) = (std::experimental::max) (x, y);

    Pack const lanes([&](auto i) {
        return static_cast<value_type>(x[Pack::size() - 1 - i]);
    });
    selected[0] = static_cast<value_type>(lanes[0]);

    return any_of(mask) && !all_of(mask) && !none_of(mask) &&
        popcount(mask) > find_first_set(mask) &&
        reduce(selected, std::plus<>{}) == value_type(0);
}

int main()
{
    auto v1 = std::experimental::simd<int>(12);
    auto v2 = std::experimental::native_simd<float>(24.0f);

    auto v3 =
        std::experimental::simd<int, std::experimental::simd_abi::scalar>(42);
    auto v4 = std::experimental::fixed_size_simd<float, 32>(3.14f);

    auto m1 = std::experimental::simd_mask<int>(true);
    auto m2 = std::experimental::native_simd_mask<float>(false);

    auto x1 = std::experimental::memory_alignment_v<
        std::experimental::native_simd<float>>;
    auto x2 = std::experimental::memory_alignment_v<
        std::experimental::simd<float, std::experimental::simd_abi::scalar>>;

    int arr[32] = {5};
    v1.copy_from(arr, std::experimental::element_aligned);
    v3.copy_from(arr, std::experimental::element_aligned);
    v1.copy_to(arr, std::experimental::element_aligned);
    v3.copy_to(arr, std::experimental::element_aligned);

    alignas(std::experimental::memory_alignment_v<
        std::experimental::native_simd<float>>) float arr2[32] = {42.f};
    v2.copy_from(arr2, std::experimental::vector_aligned);
    v2.copy_to(arr2, std::experimental::vector_aligned);

    (void) (x1);
    (void) (x2);
    (void) (v4);
    (void) (m1);
    (void) (m2);

    bool result = test_operations(v1, v1);
    result = test_operations(v2, v2) || result;
    result = test_operations(v4, v4) || result;
    result = test_operations(std::experimental::native_simd<signed char>(1),
                 std::experimental::native_simd<signed char>(2)) ||
        result;
    result = test_operations(std::experimental::native_simd<double>(1),
                 std::experimental::native_simd<double>(2)) ||
        result;
    return result ? 1 : 0;
}
