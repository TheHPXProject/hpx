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
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/tuple.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <numeric>
#include <type_traits>
#include <utility>

// the std::experimental::simd based backends (std, emulation, SVE) and the
// C++26 std::simd backend; EVE maps the packs to its own types
#if !defined(HPX_HAVE_DATAPAR_DEFAULT_EVE)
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

// The backend of a pack: the configured one, for its native and fixed size
// packs and for the scalars (the packs of one lane), and what it can do.
namespace backend_traits_test {

    namespace traits = hpx::parallel::traits;
    namespace backends = hpx::execution::datapar_backend;

    using default_backend = traits::default_datapar_backend_t;

    static_assert(std::is_same_v<
        traits::vector_pack_backend_t<traits::vector_pack_type_t<float>>,
        default_backend>);
    static_assert(std::is_same_v<
        traits::vector_pack_backend_t<traits::vector_pack_type_t<int, 4>>,
        default_backend>);
    static_assert(
        std::is_same_v<traits::vector_pack_backend_t<int>, default_backend>);

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EVE)
    static_assert(std::is_same_v<default_backend, backends::eve_t>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
    static_assert(std::is_same_v<default_backend, backends::std_simd_t>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
    static_assert(std::is_same_v<default_backend, backends::emulate_t>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_SVE)
    static_assert(std::is_same_v<default_backend, backends::sve_t>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
    static_assert(std::is_same_v<default_backend, backends::rvv_t>);
#else
    static_assert(
        std::is_same_v<default_backend, backends::std_experimental_simd_t>);
#endif

    // the capabilities of the configured backend (the gaps the algorithms
    // used to test with the backend macros); only the traits of the
    // backends of this build exist
    using configured = traits::datapar_backend_traits<default_backend>;
#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
    static_assert(!configured::has_fast_pack_operations);
#else
    static_assert(configured::has_fast_pack_operations);
#endif
    static_assert(traits::datapar_fills_with_memset<default_backend>());
#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
    static_assert(!configured::has_fast_interleave);
#else
    static_assert(configured::has_fast_interleave);
#endif
#if defined(HPX_HAVE_DATAPAR_DEFAULT_SVE)
    static_assert(!configured::has_bitonic_network);
    static_assert(configured::stores_value_type<std::int64_t>);
    // (long long is std::int64_t on some platforms, Windows for one)
    static_assert(std::is_same_v<long long, std::int64_t> ||
        !configured::stores_value_type<long long>);
    static_assert(std::is_same_v<long long, std::int64_t> ||
        !configured::loads_value_type<long long>);
    static_assert(configured::has_packs_of<std::int64_t>);
    static_assert(std::is_same_v<long long, std::int64_t> ||
        !configured::has_packs_of<long long>);
    static_assert(!configured::has_packs_of<char>);
#else
    static_assert(configured::has_packs_of<long long>);
    static_assert(configured::has_packs_of<char>);
    static_assert(configured::has_bitonic_network);
#endif

    // a backend from outside HPX describes itself with its own tag
    struct outside_backend
    {
    };
}    // namespace backend_traits_test

template <>
struct hpx::parallel::traits::datapar_backend_traits<
    backend_traits_test::outside_backend>
{
    static constexpr bool has_fast_pack_operations = true;
    static constexpr bool has_fast_interleave = false;
    static constexpr bool has_bitonic_network = false;

    template <typename T>
    static constexpr bool has_packs_of = std::is_same_v<T, float>;

    template <typename T>
    static constexpr bool loads_value_type = std::is_same_v<T, float>;

    template <typename T>
    static constexpr bool stores_value_type = std::is_same_v<T, float>;
};

static_assert(!hpx::parallel::traits::datapar_backend_traits<
    backend_traits_test::outside_backend>::has_bitonic_network);
static_assert(!hpx::parallel::traits::datapar_backend_traits<
    backend_traits_test::outside_backend>::loads_value_type<int>);

///////////////////////////////////////////////////////////////////////////////
// the pack type takes the backend, the configured one unless given
template <typename T, std::size_t N, typename Abi>
struct hpx::parallel::traits::backend_vector_pack_type<
    backend_traits_test::outside_backend, T, N, Abi>
{
    using type = std::array<T, N == 0 ? 8 : N>;
};

namespace backend_pack_type_test {

    namespace traits = hpx::parallel::traits;
    using default_backend = traits::default_datapar_backend_t;
    using backend_traits_test::outside_backend;

    static_assert(std::is_same_v<traits::vector_pack_type_t<float>,
        traits::vector_pack_type_t<float, 0, void, default_backend>>);
    static_assert(std::is_same_v<traits::vector_pack_type_t<int, 4>,
        traits::vector_pack_type_t<int, 4, void, default_backend>>);
    static_assert(std::is_same_v<
        traits::vector_pack_type_t<int, 1, void, default_backend>, int>);
    static_assert(
        std::is_same_v<traits::vector_pack_type_t<hpx::tuple<int, float>, 4>,
            hpx::tuple<traits::vector_pack_type_t<int, 4>,
                traits::vector_pack_type_t<float, 4>>>);

    // a backend from outside HPX brings its own packs, for tuples as well
    static_assert(traits::datapar_fills_with_memset<outside_backend>());
    static_assert(std::is_same_v<
        traits::vector_pack_type_t<float, 0, void, outside_backend>,
        std::array<float, 8>>);
    static_assert(
        std::is_same_v<traits::vector_pack_type_t<hpx::tuple<int, float>, 4,
                           void, outside_backend>,
            hpx::tuple<std::array<int, 4>, std::array<float, 4>>>);
}    // namespace backend_pack_type_test

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EVE)
// EVE translates some element types (with jfalcou/eve#2543 plain char to
// std::int8_t or std::uint8_t), and comparing packs of them gives a mask of
// the translated type: choose and mask_assign take a mask of any element type
// with the pack's number of lanes. Shown with an int mask on float packs.
void test_mask_element_type()
{
    using ints = eve::wide<std::int32_t, 4>;
    using floats = eve::wide<float, 4>;

    ints const lane([](auto i, auto) { return static_cast<std::int32_t>(i); });
    auto const msk = lane < ints(2);    // lanes 0 and 1

    floats const one(1.0f);
    floats const two(2.0f);
    floats const chosen = hpx::parallel::traits::choose(msk, one, two);

    floats assigned = two;
    hpx::parallel::traits::mask_assign(msk, assigned, one);

    for (int i = 0; i != 4; ++i)
    {
        float const expected = i < 2 ? 1.0f : 2.0f;
        HPX_TEST_EQ(chosen.get(i), expected);
        HPX_TEST_EQ(assigned.get(i), expected);
    }
}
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

// vector_pack_mask_to_bits, vector_pack_mask_store_bools and
// vector_pack_mask_from_bits for the native packs of all backends: the bits
// and flags of a comparison of two packs, and the round trip of bit patterns
// (bits above the last lane are ignored)
template <typename T>
void test_mask_bits()
{
    namespace traits = hpx::parallel::traits;
    using pack_type = traits::vector_pack_type_t<T>;
    using mask_type = traits::vector_pack_mask_type_t<pack_type>;
    constexpr std::size_t lanes = traits::vector_pack_size_v<pack_type>;
    static_assert(lanes <= 64);
    constexpr std::uint64_t all_lanes =
        lanes == 64 ? ~std::uint64_t(0) : (std::uint64_t(1) << lanes) - 1;

    std::uint64_t const patterns[] = {0, 1, 2, std::uint64_t(1) << (lanes - 1),
        0x5555555555555555, 0xaaaaaaaaaaaaaaaa, 0x0123456789abcdef,
        ~std::uint64_t(0)};

    for (std::uint64_t const pattern : patterns)
    {
        std::uint64_t const expected = pattern & all_lanes;

        // a comparison whose lane i is true if bit i of the pattern is set
        T lhs[lanes];
        T rhs[lanes];
        for (std::size_t i = 0; i != lanes; ++i)
        {
            lhs[i] = static_cast<T>(i % 7);
            rhs[i] =
                ((expected >> i) & 1) != 0 ? lhs[i] : static_cast<T>(i % 7 + 1);
        }
        T* lhs_ptr = lhs;
        T* rhs_ptr = rhs;
        auto const msk =
            traits::vector_pack_load<pack_type, T>::unaligned(lhs_ptr) ==
            traits::vector_pack_load<pack_type, T>::unaligned(rhs_ptr);
        HPX_TEST_EQ(traits::vector_pack_mask_to_bits(msk), expected);

        // the lanes as flags, nothing past the last one is written
        bool flags[lanes + 1];
        std::fill(std::begin(flags), std::end(flags), true);
        traits::vector_pack_mask_store_bools(msk, flags);
        for (std::size_t i = 0; i != lanes; ++i)
        {
            HPX_TEST_EQ(flags[i], ((expected >> i) & 1) != 0);
        }
        HPX_TEST(flags[lanes]);

        // the round trip, the number of lanes
        mask_type const from_bits =
            traits::vector_pack_mask_from_bits<mask_type>(pattern);
        HPX_TEST_EQ(traits::vector_pack_mask_to_bits(from_bits), expected);
        HPX_TEST_EQ(traits::count_bits(from_bits),
            static_cast<std::size_t>(std::popcount(expected)));
    }
}

// The libraries of the backends see the function objects of the standard
// library for the operations known to do the same.
namespace pack_reduction_test {

    namespace detail = hpx::parallel::detail;

    template <typename T, typename Reduce>
    using reduction_t =
        decltype(hpx::parallel::traits::detail::pack_reduction<T>(
            std::declval<Reduce>()));

    static_assert(
        std::is_same_v<reduction_t<float, detail::plus>, std::plus<>>);
    static_assert(
        std::is_same_v<reduction_t<float, std::plus<float>>, std::plus<>>);
    static_assert(std::is_same_v<reduction_t<float, std::plus<>>, std::plus<>>);
    static_assert(std::is_same_v<reduction_t<int, detail::multiplies>,
        std::multiplies<>>);
    static_assert(
        std::is_same_v<reduction_t<int, std::bit_or<int>>, std::bit_or<>>);

    // converts the values first
    static_assert(
        std::is_same_v<reduction_t<float, std::plus<int>>, std::plus<int>>);

    struct unknown
    {
        template <typename V>
        V operator()(V const& a, V const& b) const
        {
            return V(a + b);
        }
    };
    static_assert(std::is_same_v<reduction_t<float, unknown>, unknown>);
}    // namespace pack_reduction_test

template <typename T, std::size_t N, typename Reduce>
void test_reduce(Reduce r)
{
    namespace traits = hpx::parallel::traits;
    using V = traits::vector_pack_type_t<T, N>;
    constexpr std::size_t lanes = traits::vector_pack_size_v<V>;

    // (small values: floating point sums and products are exact)
    T values[lanes];
    std::generate(std::begin(values), std::end(values),
        [i = 0]() mutable { return static_cast<T>(i++ % 7 == 3 ? 2 : 1); });
    T const expected = std::accumulate(std::begin(values) + 1, std::end(values),
        values[0], [&](T a, T b) { return static_cast<T>(r(a, b)); });

    T const* first = values;
    V const v = traits::vector_pack_load<V, T>::unaligned(first);
    HPX_TEST_EQ(traits::reduce(r, v), expected);
}

template <typename T>
void test_reduce_type()
{
    auto const test = [](auto r) {
        test_reduce<T, 0>(r);
        test_reduce<T, 4>(r);
        test_reduce<T, 8>(r);
    };
    test(hpx::parallel::detail::plus{});
    test(hpx::parallel::detail::multiplies{});
    test(std::plus<>{});
    test(std::plus<T>{});
    test(std::multiplies<T>{});
    test(pack_reduction_test::unknown{});
    if constexpr (std::is_integral_v<T>)
    {
        test(std::bit_and<T>{});
        test(std::bit_or<>{});
        test(std::bit_xor<T>{});
    }
}

int hpx_main()
{
#if defined(HPX_HAVE_DATAPAR_DEFAULT_EVE)
    test_mask_element_type();
#endif
    test_iota_type<std::int8_t>();
    test_iota_type<std::uint8_t>();
    test_iota_type<std::int16_t>();
    test_iota_type<std::int32_t>();
    test_iota_type<std::uint32_t>();
    test_iota_type<std::int64_t>();
    test_iota_type<float>();
    test_iota_type<double>();

    test_reduce_type<std::int8_t>();
    test_reduce_type<std::uint16_t>();
    test_reduce_type<std::int32_t>();
    test_reduce_type<std::int64_t>();
    test_reduce_type<float>();
    test_reduce_type<double>();

#if defined(HPX_HAVE_DATAPAR)
    test_mask_bits<std::uint8_t>();
    test_mask_bits<std::int16_t>();
    test_mask_bits<int>();
    test_mask_bits<std::int64_t>();
    test_mask_bits<float>();
    test_mask_bits<double>();
#endif

    // the scalar forms
    HPX_TEST_EQ(hpx::parallel::traits::vector_pack_mask_to_bits(true),
        std::uint64_t(1));
    HPX_TEST(hpx::parallel::traits::vector_pack_mask_from_bits<bool>(3));
    HPX_TEST(!hpx::parallel::traits::vector_pack_mask_from_bits<bool>(2));
    bool flag = false;
    hpx::parallel::traits::vector_pack_mask_store_bools(true, &flag);
    HPX_TEST(flag);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
