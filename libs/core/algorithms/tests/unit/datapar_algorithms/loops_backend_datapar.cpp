//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The datapar loops use the packs of the policy's backend (see
// policy_datapar_backend_t). The backend defined here has packs of one lane
// only, the elements themselves, whatever the configured backend is: none of
// its loops may see one of the configured backend's packs.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <numeric>
#include <type_traits>
#include <utility>

namespace ex = hpx::execution;
namespace traits = hpx::parallel::traits;
namespace util = hpx::parallel::util;

///////////////////////////////////////////////////////////////////////////////
struct one_lane_backend
{
};

template <>
struct hpx::parallel::traits::is_datapar_backend<one_lane_backend>
  : std::true_type
{
};

template <>
struct hpx::parallel::traits::datapar_backend_traits<one_lane_backend>
{
    static constexpr bool has_fast_pack_operations = false;
    static constexpr bool has_fast_interleave = false;
    static constexpr bool has_bitonic_network = false;

    // (no packs of double)
    template <typename T>
    static constexpr bool has_packs_of = !std::is_same_v<T, double>;

    template <typename T>
    static constexpr bool loads_value_type = has_packs_of<T>;

    template <typename T>
    static constexpr bool stores_value_type = has_packs_of<T>;
};

template <typename T, std::size_t N, typename Abi>
struct hpx::parallel::traits::backend_vector_pack_type<one_lane_backend, T, N,
    Abi>
{
    using type = T;
};

using default_policy = std::decay_t<decltype(ex::simd)>;
using one_lane_policy =
    std::decay_t<decltype(ex::simd.with(one_lane_backend{}))>;
using fixed_one_lane_policy =
    std::decay_t<decltype(ex::fixed_size_simd<4>.with(one_lane_backend{}))>;

///////////////////////////////////////////////////////////////////////////////
// the packs of a policy
static_assert(std::is_same_v<traits::policy_datapar_packs_t<default_policy>,
    traits::datapar_packs<>>);
static_assert(std::is_same_v<traits::policy_datapar_packs_t<one_lane_policy>,
    traits::datapar_packs<0, one_lane_backend>>);
static_assert(
    std::is_same_v<traits::policy_datapar_packs_t<fixed_one_lane_policy>,
        traits::datapar_packs<4, one_lane_backend>>);
static_assert(
    std::is_same_v<traits::datapar_pack_t<traits::datapar_packs<>, int>,
        traits::vector_pack_type_t<int>>);
static_assert(
    std::is_same_v<traits::datapar_pack_t<traits::datapar_packs<4>, int>,
        traits::vector_pack_type_t<int, 4>>);
static_assert(std::is_same_v<
    traits::datapar_pack_t<traits::datapar_packs<0, one_lane_backend>, int>,
    int>);

// which value types and iterators have packs is the backend's
static_assert(hpx::parallel::detail::is_vectorizable_value_type_v<double>);
static_assert(!hpx::parallel::detail::is_vectorizable_value_type_v<double,
    one_lane_backend>);
static_assert(
    util::detail::iterator_datapar_compatible_v<int*, one_lane_backend>);
static_assert(
    !util::detail::iterator_datapar_compatible_v<double*, one_lane_backend>);
static_assert(!util::detail::iterators_datapar_compatible_v<int*, double*,
    one_lane_backend>);
static_assert(util::detail::iterators_datapar_compatible_v<int*, float*,
    one_lane_backend>);
static_assert(!util::detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<int*, double*>, one_lane_backend>);

///////////////////////////////////////////////////////////////////////////////
// the number of calls of the loops' functions with packs and with elements
struct calls
{
    template <typename V>
    void add(V const&)
    {
        ++(traits::is_vector_pack_v<V> ? packs : elements);
    }

    std::size_t packs = 0;
    std::size_t elements = 0;
};

// Every loop with the given policy; expects packs if (and only if) the
// policy's backend is the configured one.
template <typename ExPolicy, typename T>
void test_loops()
{
    constexpr bool expect_packs =
        std::is_same_v<traits::policy_datapar_backend_t<ExPolicy>,
            traits::default_datapar_backend_t>;
    constexpr std::size_t count = 1007;

    // the transform loops use packs only if input and output are aligned alike
    alignas(128) std::array<T, count> a{};
    alignas(128) std::array<T, count> b{};
    std::array<T, count> expected{};
    std::iota(a.begin(), a.end(), T(0));
    std::iota(expected.begin(), expected.end(), T(1));

    ExPolicy policy{};
    T* const first = a.data();
    T* const last = first + count;

    auto const check_calls = [&](calls const& c) {
        if constexpr (expect_packs)
        {
            HPX_TEST_LT(std::size_t(0), c.packs);
        }
        else
        {
            HPX_TEST_EQ(c.packs, std::size_t(0));
            HPX_TEST_EQ(c.elements, count);
        }
    };

    // the functions of these get pointers to the packs
    auto const by_pointer = [&](auto&& loop) {
        calls c;
        loop([&c](auto it) { c.add(*it); });
        check_calls(c);
    };
    by_pointer([&](auto f) { util::loop(policy, first, last, f); });
    by_pointer([&](auto f) { util::const_loop(policy, first, last, f); });
    by_pointer([&](auto f) { util::loop_n<ExPolicy>(first, count, f); });
    by_pointer([&](auto f) { util::const_loop_n<ExPolicy>(first, count, f); });

    // and of these the packs
    auto const by_value = [&](auto&& loop) {
        calls c;
        loop([&c](auto const& v) { c.add(v); });
        check_calls(c);
    };
    by_value([&](auto f) { util::loop_ind<ExPolicy>(first, last, f); });
    by_value([&](auto f) { util::loop_n_ind<ExPolicy>(first, count, f); });

    auto const with_index = [&](auto&& loop) {
        calls c;
        loop([&c](auto const& v, std::size_t) { c.add(v); });
        check_calls(c);
    };
    with_index([&](auto f) { util::loop_idx_n<ExPolicy>(0, first, count, f); });
    with_index(
        [&](auto f) { util::const_loop_idx_n<ExPolicy>(0, first, count, f); });

    {
        calls c;
        auto const pos = util::const_loop_find_n<ExPolicy>(
            first, count, [&c](auto const& v) {
                c.add(v);
                return v == decltype(v + v)(T(count - 1));
            });
        HPX_TEST_EQ(pos, count - 1);
        check_calls(c);
    }

    // the transform loops store what the function returns
    auto const transforms = [&](auto&& loop) {
        std::fill(b.begin(), b.end(), T(0));
        calls c;
        loop(c);
        check_calls(c);
        HPX_TEST(b == expected);
    };
    transforms([&](calls& c) {
        util::transform_loop(policy, first, last, b.data(), [&c](auto it) {
            c.add(*it);
            return *it + T(1);
        });
    });
    transforms([&](calls& c) {
        util::transform_loop_n<ExPolicy>(first, count, b.data(), [&c](auto it) {
            c.add(*it);
            return *it + T(1);
        });
    });
    transforms([&](calls& c) {
        util::transform_loop_ind(
            policy, first, last, b.data(), [&c](auto const& v) {
                c.add(v);
                return v + T(1);
            });
    });
    transforms([&](calls& c) {
        util::transform_loop_n_ind<ExPolicy>(
            first, count, b.data(), [&c](auto const& v) {
                c.add(v);
                return v + T(1);
            });
    });

    alignas(128) std::array<T, count> ones_values{};
    std::fill(ones_values.begin(), ones_values.end(), T(1));
    T const* const ones = ones_values.data();
    transforms([&](calls& c) {
        util::transform_binary_loop<ExPolicy>(
            first, last, ones, b.data(), [&c](auto it1, auto it2) {
                c.add(*it1);
                return *it1 + *it2;
            });
    });
    transforms([&](calls& c) {
        util::transform_binary_loop<ExPolicy>(first, last, ones, ones + count,
            b.data(), [&c](auto it1, auto it2) {
                c.add(*it1);
                return *it1 + *it2;
            });
    });
    transforms([&](calls& c) {
        util::transform_binary_loop_n<ExPolicy>(
            first, count, ones, b.data(), [&c](auto it1, auto it2) {
                c.add(*it1);
                return *it1 + *it2;
            });
    });
    transforms([&](calls& c) {
        util::transform_binary_loop_ind<ExPolicy>(
            first, last, ones, b.data(), [&c](auto const& v1, auto const& v2) {
                c.add(v1);
                return v1 + v2;
            });
    });
    transforms([&](calls& c) {
        util::transform_binary_loop_ind_n<ExPolicy>(
            first, count, ones, b.data(), [&c](auto const& v1, auto const& v2) {
                c.add(v1);
                return v1 + v2;
            });
    });

    // nothing above changed the input
    std::iota(b.begin(), b.end(), T(0));
    HPX_TEST(a == b);
}

int hpx_main()
{
    test_loops<default_policy, int>();
    test_loops<default_policy, float>();
    test_loops<one_lane_policy, int>();
    test_loops<one_lane_policy, float>();
    test_loops<fixed_one_lane_policy, int>();

    // the backend has no packs of double
    test_loops<one_lane_policy, double>();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
