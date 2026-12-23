//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// lexicographical_compare, is_heap and is_heap_until called with the policies
// other than the vectorpack ones run the datapar kernels with to_simd(policy)
// where the result can't differ from the scalar algorithm (comparators known
// to order with < or >, see datapar_order_range). Check which calls do, and
// the results of the algorithms against std::lexicographical_compare,
// std::is_heap and std::is_heap_until. (With the emulation, these policies
// keep the scalar loops.)
//
// The test functions, shared by order_kernel_datapar and its siblings: each
// executable tests a few of them, as the memory of compiling them grows with
// the number of policies and types.

#pragma once

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T,
    typename Comp = hpx::parallel::detail::less, typename Proj = hpx::identity,
    typename Iter1 = typename std::vector<T>::iterator, typename Iter2 = Iter1>
constexpr bool compare_kernel =
    detail::datapar_order_applies2<ExPolicy, Iter1, Iter2, Comp, Proj, Proj>();

template <typename ExPolicy, typename T,
    typename Comp = hpx::parallel::detail::less, typename Proj = hpx::identity,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool heap_kernel =
    detail::datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD) ||                              \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(compare_kernel<seq_policy, int>);
static_assert(compare_kernel<par_policy, double>);
static_assert(compare_kernel<par_unseq_policy, std::uint8_t>);
static_assert(compare_kernel<seq_policy, float, std::less<>>);
static_assert(compare_kernel<seq_policy, int, std::less<int>>);
static_assert(compare_kernel<seq_policy, int, std::greater<int>>);
static_assert(compare_kernel<par_policy, std::int64_t, std::ranges::less>);
static_assert(compare_kernel<seq_policy, int, std::less<>, std::identity>);
static_assert(compare_kernel<seq_policy, int, std::less<>, hpx::identity,
    int const*, int*>);
static_assert(detail::datapar_order_applies_zip_v<seq_policy,
    hpx::util::zip_iterator<int*, int const*>, std::less<>>);

// the vectorpack policies take the kernels with these comparators too,
// comparing packs with hpx::parallel::detail::less instead
static_assert(detail::datapar_lexicographical_compare_applies<
    hpx::util::zip_iterator<int*, int*>, std::less<int>, hpx::identity,
    hpx::identity>::value);

// with the packs of the number of lanes the policy asks for: a predicate that
// takes the native packs only isn't called with others (SVE gives the native
// pack for any requested number)
namespace order_kernel_tests {
    struct native_less
    {
        using pack = hpx::parallel::traits::vector_pack_type_t<int>;

        bool operator()(int lhs, int rhs) const
        {
            return lhs < rhs;
        }

        auto operator()(pack const& lhs, pack const& rhs) const
        {
            return lhs < rhs;
        }
    };
}    // namespace order_kernel_tests

static_assert(std::is_same_v<hpx::parallel::traits::vector_pack_type_t<int>,
                  hpx::parallel::traits::vector_pack_type_t<int, 2>> ||
    !detail::datapar_lexicographical_compare_applies<
        hpx::util::zip_iterator<int*, int*>, order_kernel_tests::native_less,
        hpx::identity, hpx::identity,
        hpx::parallel::traits::datapar_packs<2>>::value);
static_assert(detail::datapar_lexicographical_compare_applies<
    hpx::util::zip_iterator<int*, int*>, std::less<int>, hpx::identity,
    hpx::identity, hpx::parallel::traits::datapar_packs<2>>::value);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the scalar algorithm
static_assert(!compare_kernel<seq_policy, int>);
#endif

// the heap kernel needs a shuffle that doubles the parents
// (has_fast_interleave), which EVE, SVE, RVV and the emulation have
// (std::experimental::simd and std::simd build it lane by lane)
#if defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(heap_kernel<seq_policy, int>);
static_assert(heap_kernel<par_policy, double>);
static_assert(heap_kernel<seq_policy, std::uint8_t, std::less<std::uint8_t>>);
static_assert(heap_kernel<seq_policy, float, std::greater<>>);
static_assert(heap_kernel<par_unseq_policy, std::int64_t, std::ranges::less>);
static_assert(heap_kernel<seq_policy, int, std::less<>, hpx::identity, int*>);
static_assert(heap_kernel<simd_policy, int, std::less<int>>);
static_assert(heap_kernel<simd_policy, int>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// only the vectorpack policies take kernels under the emulation
static_assert(!heap_kernel<seq_policy, int>);
static_assert(heap_kernel<simd_policy, int>);
static_assert(heap_kernel<par_simd_policy, double>);
#else
static_assert(!heap_kernel<seq_policy, int>);
static_assert(!heap_kernel<simd_policy, int>);
#endif

// the vectorpack policies don't need datapar_order_applies2
static_assert(!compare_kernel<simd_policy, int>);
static_assert(!compare_kernel<par_simd_policy, int>);

// not for value types the backends don't put into packs, for different value
// types, for comparators that aren't < or > on the value type, for
// projections, for ranges that aren't contiguous and for volatile elements
static_assert(!compare_kernel<seq_policy, bool>);
static_assert(!compare_kernel<seq_policy, long double>);
static_assert(!compare_kernel<seq_policy, int, std::less<>, hpx::identity,
    std::vector<int>::iterator, std::vector<long long>::iterator>);
static_assert(!compare_kernel<seq_policy, int, std::less<long>>);
static_assert(!compare_kernel<seq_policy, double, std::less<int>>);
static_assert(!compare_kernel<seq_policy, int, std::less_equal<>>);
static_assert(!compare_kernel<seq_policy, int, bool (*)(int, int)>);
static_assert(!compare_kernel<seq_policy, int, std::less<>, int (*)(int)>);
static_assert(!compare_kernel<seq_policy, int, std::less<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(!compare_kernel<seq_policy, int, std::less<>, hpx::identity,
    int volatile*>);

static_assert(!heap_kernel<seq_policy, bool>);
static_assert(!heap_kernel<seq_policy, long double>);
static_assert(!heap_kernel<seq_policy, int, std::less<long>>);
static_assert(!heap_kernel<seq_policy, int, std::less_equal<>>);
static_assert(!heap_kernel<seq_policy, int, bool (*)(int, int)>);
static_assert(!heap_kernel<seq_policy, int, std::less<>, int (*)(int)>);
static_assert(!heap_kernel<seq_policy, int, std::less<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(
    !heap_kernel<seq_policy, int, std::less<>, hpx::identity, int volatile*>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
T value_of(std::size_t i)
{
    return static_cast<T>(i % 100 + 1);
}

template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T, 0>>;

// lexicographical_compare: all counts up to a few packs, a smaller and a
// larger element at every position, ranges of different lengths, ranges that
// are aligned alike and differently
template <typename ExPolicy, typename T>
void test_compare_positions(ExPolicy&& policy)
{
    constexpr std::size_t lanes = lanes_of<T>;
    std::size_t const max_count = 4 * lanes + 3;

    std::vector<T> a(max_count + lanes + 1), b(max_count + lanes + 1);
    for (std::size_t offset1 = 0; offset1 != lanes; ++offset1)
    {
        for (std::size_t offset2 : {std::size_t(0), lanes - 1})
        {
            auto const p1 = a.begin() + static_cast<std::ptrdiff_t>(offset1);
            auto const p2 = b.begin() + static_cast<std::ptrdiff_t>(offset2);
            for (std::size_t count = 0; count <= max_count; ++count)
            {
                auto const n = static_cast<std::ptrdiff_t>(count);
                for (std::ptrdiff_t i = 0; i <= n; ++i)
                {
                    p1[i] = value_of<T>(static_cast<std::size_t>(i));
                    p2[i] = value_of<T>(static_cast<std::size_t>(i));
                }

                // equal ranges, and one a prefix of the other
                HPX_TEST(!hpx::lexicographical_compare(
                    policy, p1, p1 + n, p2, p2 + n));
                HPX_TEST(hpx::lexicographical_compare(
                    policy, p1, p1 + n, p2, p2 + n + 1));
                HPX_TEST(!hpx::lexicographical_compare(
                    policy, p1, p1 + n + 1, p2, p2 + n));

                for (std::ptrdiff_t d = 0; d != n; ++d)
                {
                    p2[d] = static_cast<T>(p2[d] + 1);
                    HPX_TEST(hpx::lexicographical_compare(
                        policy, p1, p1 + n, p2, p2 + n));
                    HPX_TEST(!hpx::lexicographical_compare(
                        policy, p2, p2 + n, p1, p1 + n));
                    // the first difference decides, not the lengths
                    HPX_TEST(!hpx::lexicographical_compare(
                        policy, p2, p2 + n, p1, p1 + n + 1));
                    p2[d] = value_of<T>(static_cast<std::size_t>(d));
                }
            }
        }
    }
}

// is_heap and is_heap_until: all counts up to a few packs, a child ordered
// before its parent at every position, ranges starting at every alignment
template <typename ExPolicy, typename T, typename Comp>
void test_heap_positions(ExPolicy&& policy, Comp comp)
{
    constexpr std::size_t lanes = lanes_of<T>;
    std::size_t const max_count = 4 * lanes + 3;

    std::vector<T> a(max_count + lanes);
    for (std::size_t offset = 0; offset != lanes; ++offset)
    {
        auto const p = a.begin() + static_cast<std::ptrdiff_t>(offset);
        for (std::size_t count = 0; count <= max_count; ++count)
        {
            auto const n = static_cast<std::ptrdiff_t>(count);
            for (std::ptrdiff_t i = 0; i != n; ++i)
            {
                p[i] = value_of<T>(static_cast<std::size_t>(i));
            }
            // a sorted range is a heap: the parent is ordered first
            std::sort(p, p + n, [&](T x, T y) { return comp(y, x); });
            HPX_TEST(hpx::is_heap(policy, p, p + n, comp));
            HPX_TEST(hpx::is_heap_until(policy, p, p + n, comp) == p + n);

            for (std::ptrdiff_t d = 1; d < n; ++d)
            {
                T const saved = p[d];
                T const parent = p[(d - 1) / 2];
                // a child ordered before its parent
                p[d] = comp(T(1), T(2)) ? static_cast<T>(parent + 1) :
                                          static_cast<T>(parent - 1);
                HPX_TEST(!hpx::is_heap(policy, p, p + n, comp));
                HPX_TEST(hpx::is_heap_until(policy, p, p + n, comp) == p + d);
                p[d] = saved;
            }
        }
    }
}

// < of floating point orders as the scalar loop does: NaN is neither less
// nor greater, -0.0 isn't less than +0.0
template <typename ExPolicy, typename T>
void test_floating_point(ExPolicy&& policy)
{
    std::size_t const count = 3 * lanes_of<T> + 1;
    T const nan = std::numeric_limits<T>::quiet_NaN();
    for (std::size_t d = 0; d != count; ++d)
    {
        std::vector<T> a(count, T(1)), b(count, T(1));
        a[d] = T(-0.0);
        b[d] = T(0.0);
        HPX_TEST(!hpx::lexicographical_compare(
            policy, a.begin(), a.end(), b.begin(), b.end()));
        HPX_TEST(!hpx::lexicographical_compare(
            policy, b.begin(), b.end(), a.begin(), a.end()));

        // NaN decides nothing, the next difference does
        a[d] = nan;
        b[count - 1] = T(2);
        HPX_TEST_EQ(hpx::lexicographical_compare(
                        policy, a.begin(), a.end(), b.begin(), b.end()),
            std::lexicographical_compare(
                a.begin(), a.end(), b.begin(), b.end()));
        HPX_TEST_EQ(hpx::lexicographical_compare(
                        policy, b.begin(), b.end(), a.begin(), a.end()),
            std::lexicographical_compare(
                b.begin(), b.end(), a.begin(), a.end()));

        // a heap with NaN (which no comparison orders first) and -0.0
        std::vector<T> h(count);
        for (std::size_t i = 0; i != count; ++i)
            h[i] = static_cast<T>(count - i);
        h[d] = nan;
        HPX_TEST(hpx::is_heap_until(policy, h.begin(), h.end()) ==
            std::is_heap_until(h.begin(), h.end()));
        h[d] = T(-0.0);
        HPX_TEST(hpx::is_heap_until(policy, h.begin(), h.end()) ==
            std::is_heap_until(h.begin(), h.end()));
    }
}

///////////////////////////////////////////////////////////////////////////////
// the algorithms against std::lexicographical_compare, std::is_heap and
// std::is_heap_until
template <typename ExPolicy, typename T>
void test_algorithms(ExPolicy&& policy, std::size_t const size)
{
    std::vector<T> a(size), b(size + 3);
    for (std::size_t i = 0; i != b.size(); ++i)
    {
        if (i < size)
            a[i] = value_of<T>(i);
        b[i] = value_of<T>(i);
    }
    auto const b_end = b.begin() + static_cast<std::ptrdiff_t>(size);

    std::vector<std::size_t> positions = {0, size / 3, size / 2, size - 1};
    for (std::size_t d : positions)
    {
        if (d >= size)
            continue;

        for (T const diff : {T(1), T(2)})
        {
            // b[d] larger, then a[d] larger
            T const saved = b[d];
            b[d] = static_cast<T>(diff == T(1) ? saved + 1 : saved - 1);

            HPX_TEST_EQ(hpx::lexicographical_compare(
                            policy, a.begin(), a.end(), b.begin(), b_end),
                std::lexicographical_compare(
                    a.begin(), a.end(), b.begin(), b_end));
            HPX_TEST_EQ(hpx::lexicographical_compare(
                            policy, b.begin(), b_end, a.begin(), a.end()),
                std::lexicographical_compare(
                    b.begin(), b_end, a.begin(), a.end()));
            HPX_TEST_EQ(hpx::ranges::lexicographical_compare(
                            policy, a, std::vector<T>(b.begin(), b_end)),
                std::lexicographical_compare(
                    a.begin(), a.end(), b.begin(), b_end));
            HPX_TEST_EQ(hpx::lexicographical_compare(policy, a.begin(), a.end(),
                            b.begin(), b_end, std::greater<T>()),
                std::lexicographical_compare(
                    a.begin(), a.end(), b.begin(), b_end, std::greater<T>()));

            b[d] = saved;
        }
    }

    // equal ranges, and ranges of different lengths
    HPX_TEST(!hpx::lexicographical_compare(
        policy, a.begin(), a.end(), b.begin(), b_end));
    HPX_TEST(hpx::lexicographical_compare(
        policy, a.begin(), a.end(), b.begin(), b.end()));
    HPX_TEST(!hpx::lexicographical_compare(
        policy, b.begin(), b.end(), a.begin(), a.end()));
    HPX_TEST(!hpx::lexicographical_compare(
        policy, a.begin(), a.end(), b.begin(), b_end, std::less<T>()));
    HPX_TEST(hpx::lexicographical_compare(
        policy, a.begin(), a.end(), b.begin(), b.end(), std::ranges::less()));

    // heaps: a sorted range, then one broken at a few positions
    std::vector<T> h(a);
    std::sort(h.begin(), h.end(), std::greater<T>());
    HPX_TEST(hpx::is_heap(policy, h.begin(), h.end()));
    HPX_TEST(hpx::is_heap(policy, h.begin(), h.end(), std::less<T>()));
    HPX_TEST(hpx::ranges::is_heap(policy, h));
    HPX_TEST(hpx::is_heap_until(policy, h.begin(), h.end()) == h.end());
    HPX_TEST_EQ(hpx::is_heap(policy, h.begin(), h.end(), std::greater<T>()),
        std::is_heap(h.begin(), h.end(), std::greater<T>()));

    for (std::size_t d : positions)
    {
        if (d == 0 || d >= size)
            continue;

        T const saved = h[d];
        h[d] = static_cast<T>(h[(d - 1) / 2] + 1);
        HPX_TEST_EQ(hpx::is_heap(policy, h.begin(), h.end()),
            std::is_heap(h.begin(), h.end()));
        HPX_TEST(hpx::is_heap_until(policy, h.begin(), h.end()) ==
            std::is_heap_until(h.begin(), h.end()));
        HPX_TEST(hpx::ranges::is_heap_until(policy, h) ==
            std::is_heap_until(h.begin(), h.end()));
        h[d] = saved;
    }

    // a min-heap
    std::sort(h.begin(), h.end());
    HPX_TEST(hpx::is_heap(policy, h.begin(), h.end(), std::greater<T>()));
    HPX_TEST(hpx::is_heap_until(policy, h.begin(), h.end(),
                 std::ranges::greater()) == h.end());
}

template <typename T>
void test_algorithms_all(std::size_t const size)
{
    using namespace hpx::execution;
    constexpr std::size_t lanes = lanes_of<T>;

    test_algorithms<sequenced_policy const&, T>(seq, size);
    test_algorithms<parallel_policy const&, T>(par, size);
    test_algorithms<parallel_unsequenced_policy const&, T>(par_unseq, size);

    // parts that start at different alignments (and, for is_heap, at odd
    // indices)
    auto const chunked =
        par.with(hpx::execution::experimental::static_chunk_size(lanes + 3),
            hpx::execution::experimental::num_cores(4));
    test_algorithms<decltype(chunked) const&, T>(chunked, size);

    test_algorithms<simd_policy const&, T>(simd, size);
    test_algorithms<par_simd_policy const&, T>(par_simd, size);
}
