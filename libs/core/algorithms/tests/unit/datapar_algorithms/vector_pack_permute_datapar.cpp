//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The shuffles with fixed patterns of the vector pack traits, lane by lane:
// vector_pack_reverse, vector_pack_swap_adjacent<G> and
// vector_pack_blend_adjacent<G> for each group size G, with the native and
// fixed size packs of each backend. The std::simd backend doesn't have
// them (the merge kernel, which uses them, isn't enabled there).

#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>

#if !defined(HPX_HAVE_DATAPAR_STD_SIMD)
namespace traits = hpx::parallel::traits;

template <typename V>
using lanes_type =
    std::array<typename V::value_type, traits::vector_pack_size_v<V>>;

// (the load and store traits take the pointer and the pack as lvalues)
template <typename V>
V load(lanes_type<V> const& lanes)
{
    using T = typename V::value_type;
    T const* src = lanes.data();
    return traits::vector_pack_load<V, T>::unaligned(src);
}

template <typename V>
lanes_type<V> store(V v)
{
    using T = typename V::value_type;
    lanes_type<V> lanes{};
    T* dest = lanes.data();
    traits::vector_pack_store<V, T>::unaligned(v, dest);
    return lanes;
}

template <typename V, std::size_t G>
void test_group(lanes_type<V> const& a, lanes_type<V> const& b)
{
    constexpr std::size_t size = traits::vector_pack_size_v<V>;

    auto const swapped =
        store(traits::vector_pack_swap_adjacent<G>(load<V>(a)));
    auto const blended =
        store(traits::vector_pack_blend_adjacent<G>(load<V>(a), load<V>(b)));

    for (std::size_t i = 0; i != size; ++i)
    {
        HPX_TEST_EQ(swapped[i], a[i ^ G]);
        HPX_TEST_EQ(blended[i], (i & G) != 0 ? b[i] : a[i]);
    }
}

template <typename V>
void test_permute()
{
    using T = typename V::value_type;
    constexpr std::size_t size = traits::vector_pack_size_v<V>;

    // distinct values in all lanes of both packs (at most 2 * 64 lanes of
    // 8 bit integers)
    lanes_type<V> a{};
    lanes_type<V> b{};
    for (std::size_t i = 0; i != size; ++i)
    {
        a[i] = static_cast<T>(i);
        b[i] = static_cast<T>(size + i);
    }

    auto const reversed = store(traits::vector_pack_reverse(load<V>(a)));
    for (std::size_t i = 0; i != size; ++i)
    {
        HPX_TEST_EQ(reversed[i], a[size - 1 - i]);
    }

    // the group sizes 1, 2, 4, ..., size / 2
    [&]<std::size_t... K>(std::index_sequence<K...>) {
        (test_group<V, std::size_t(1) << K>(a, b), ...);
    }(std::make_index_sequence<std::bit_width(size) - 1>{});
}

template <typename T>
void test_type()
{
    test_permute<traits::vector_pack_type_t<T>>();
    test_permute<traits::vector_pack_type_t<T, 4>>();
    test_permute<traits::vector_pack_type_t<T, 8>>();
    test_permute<traits::vector_pack_type_t<T, 16>>();
}

#endif

int hpx_main()
{
#if !defined(HPX_HAVE_DATAPAR_STD_SIMD)
    test_type<std::int8_t>();
    test_type<std::uint8_t>();
    test_type<std::int16_t>();
    test_type<std::int32_t>();
    test_type<std::uint32_t>();
    test_type<std::int64_t>();
    test_type<float>();
    test_type<double>();
#endif

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
