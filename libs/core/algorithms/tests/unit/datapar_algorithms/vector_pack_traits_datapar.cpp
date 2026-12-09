//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The packs of the native and of the fixed size policies must be recognized
// as vector packs. If they aren't, the datapar algorithms silently take their
// scalar path for (par_)fixed_size_simd<N>, which only shows in the timings:
// with libstdc++ the fixed size packs weren't recognized, because the N of
// simd_abi::fixed_size is an int there and the trait deduced a std::size_t.

#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>

// the std::experimental::simd based backends (std, emulation, SVE) and the
// C++26 std::simd backend; EVE maps the packs to its own types
#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD) ||                             \
    defined(HPX_HAVE_DATAPAR_STD_SIMD)
using hpx::parallel::traits::is_scalar_vector_pack_v;
using hpx::parallel::traits::is_vector_pack_v;
using hpx::parallel::traits::vector_pack_type_t;

template <typename T, std::size_t N = 0>
constexpr bool is_pack = is_vector_pack_v<vector_pack_type_t<T, N>> &&
    !is_scalar_vector_pack_v<vector_pack_type_t<T, N>>;

static_assert(!is_vector_pack_v<int>);
static_assert(is_scalar_vector_pack_v<int>);

// the native packs
static_assert(is_pack<int>);
static_assert(is_pack<double>);

// fixed size packs
static_assert(is_pack<int, 8>);
static_assert(is_pack<std::int64_t, 4>);
static_assert(is_pack<float, 16>);
static_assert(is_pack<std::uint8_t, 32>);
#endif

// vector_pack_iota gives the lane indices, for all backends
template <typename V>
void test_iota()
{
    using T = typename V::value_type;
    constexpr std::size_t size = hpx::parallel::traits::vector_pack_size_v<V>;

    V v = hpx::parallel::traits::vector_pack_iota<V>();
    for (std::size_t e = 0; e != size; ++e)
    {
        HPX_TEST_EQ(hpx::parallel::traits::get(v, e), static_cast<T>(e));
    }

    // consecutive indices from 1000 (from 100 for 8 bit integers)
    T const first = static_cast<T>(sizeof(T) == 1 ? 100 : 1000);
    V w = hpx::parallel::traits::vector_pack_iota<V>() + V(first);
    for (std::size_t e = 0; e != size; ++e)
    {
        HPX_TEST_EQ(
            hpx::parallel::traits::get(w, e), static_cast<T>(first + e));
    }
}

template <typename T>
void test_iota_type()
{
    using hpx::parallel::traits::vector_pack_type_t;

    test_iota<vector_pack_type_t<T>>();
    test_iota<vector_pack_type_t<T, 4>>();
    test_iota<vector_pack_type_t<T, 8>>();
    test_iota<vector_pack_type_t<T, 16>>();
}

int hpx_main()
{
    test_iota_type<std::int8_t>();
    test_iota_type<std::uint8_t>();
    test_iota_type<std::int16_t>();
    test_iota_type<std::int32_t>();
    test_iota_type<std::uint32_t>();
    test_iota_type<std::int64_t>();
    test_iota_type<float>();
    test_iota_type<double>();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
