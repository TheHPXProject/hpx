//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// adjacent_find and find_first_of called with the policies other than the
// vectorpack ones compare with the native pack where the result can't differ
// from the scalar algorithm (datapar_equality_applies). Check which calls do,
// the kernels themselves (run directly, so that the emulation, where these
// policies keep the scalar loops, tests them too), and the results of the
// algorithms against std::adjacent_find and std::find_first_of.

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
    typename Pred = hpx::parallel::detail::equal_to,
    typename Proj = hpx::identity,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool adjacent_find_kernel = detail::datapar_equality_applies<ExPolicy,
    Iter, Iter, hpx::parallel::util::invoke_projected<Pred, Proj>>();

template <typename ExPolicy, typename T,
    typename Pred = hpx::parallel::detail::equal_to,
    typename Proj = hpx::identity,
    typename Iter1 = typename std::vector<T>::iterator, typename Iter2 = Iter1>
constexpr bool find_first_of_kernel =
    detail::datapar_find_first_of_applies<ExPolicy, Iter1, Iter2, Pred, Proj,
        Proj>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(adjacent_find_kernel<seq_policy, int>);
static_assert(adjacent_find_kernel<par_policy, double, std::equal_to<>>);
static_assert(adjacent_find_kernel<par_unseq_policy, std::uint8_t,
    std::ranges::equal_to, std::identity>);
static_assert(adjacent_find_kernel<seq_policy, int, std::equal_to<int>,
    hpx::identity, int const*>);

static_assert(find_first_of_kernel<seq_policy, int>);
static_assert(find_first_of_kernel<par_policy, double, std::equal_to<>>);
static_assert(find_first_of_kernel<seq_policy, int, std::ranges::equal_to>);

// the other comparisons HPX knows are replaced as well
static_assert(adjacent_find_kernel<seq_policy, int, std::not_equal_to<>>);
static_assert(find_first_of_kernel<seq_policy, int, std::not_equal_to<>>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the scalar algorithm
static_assert(!adjacent_find_kernel<seq_policy, int>);
static_assert(!find_first_of_kernel<seq_policy, int>);
#endif

// find_first_of with the vectorpack policies takes the kernel, under every
// backend, for the known equality predicates and for the predicates and
// projections that accept packs
static_assert(find_first_of_kernel<simd_policy, int>);
static_assert(find_first_of_kernel<par_simd_policy, double, std::equal_to<>>);
static_assert(find_first_of_kernel<simd_policy, int, std::not_equal_to<>>);
static_assert(!find_first_of_kernel<simd_policy, int, bool (*)(int, int)>);
static_assert(!find_first_of_kernel<par_simd_policy, int, std::equal_to<>,
    hpx::identity, std::deque<int>::iterator>);

// not for predicates that aren't known comparisons or marked with
// hpx::simd_safe, for projections, for value types the backends
// don't put into packs, for ranges that aren't contiguous and for volatile
// elements
static_assert(!adjacent_find_kernel<seq_policy, int, bool (*)(int, int)>);
static_assert(!adjacent_find_kernel<seq_policy, int, std::equal_to<long long>>);
static_assert(
    !adjacent_find_kernel<seq_policy, int, std::equal_to<>, int (*)(int)>);
static_assert(!adjacent_find_kernel<seq_policy, bool>);
static_assert(!adjacent_find_kernel<seq_policy, long double>);
static_assert(!adjacent_find_kernel<seq_policy, int, std::equal_to<>,
    hpx::identity, std::deque<int>::iterator>);
static_assert(!adjacent_find_kernel<seq_policy, int, std::equal_to<>,
    hpx::identity, int volatile*>);
static_assert(!find_first_of_kernel<seq_policy, int, bool (*)(int, int)>);
static_assert(
    !find_first_of_kernel<seq_policy, int, std::equal_to<>, int (*)(int)>);
static_assert(!find_first_of_kernel<seq_policy, int, std::equal_to<>,
    hpx::identity, std::vector<int>::iterator, std::vector<long>::iterator>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
using native_pack = hpx::parallel::traits::vector_pack_type_t<T, 0>;

template <typename T>
constexpr std::size_t lanes_of =
    hpx::parallel::traits::vector_pack_size_v<native_pack<T>>;

// distinct values: value_of(i) != value_of(i + 1)
template <typename T>
T value_of(std::size_t i)
{
    return static_cast<T>(i % 100 + 1);
}

template <typename T>
std::vector<T> distinct_values(std::size_t const count)
{
    std::vector<T> v(count);
    for (std::size_t i = 0; i != count; ++i)
    {
        v[i] = value_of<T>(i);
    }
    return v;
}

// the kernels against std::adjacent_find and std::find_first_of: all counts
// up to a few packs, a match at every position
template <typename T>
void test_kernels()
{
    using kernel_policy = hpx::execution::simd_policy;
    constexpr std::size_t lanes = lanes_of<T>;
    detail::equal_to const pred;
    hpx::identity const proj;

    for (std::size_t count = 0; count <= 4 * lanes + 3; ++count)
    {
        std::vector<T> a = distinct_values<T>(count);

        // nothing found
        HPX_TEST(detail::datapar_adjacent_find<kernel_policy>::call(
                     a.begin(), a.end(), pred) == a.end());

        std::vector<T> const needles = {T(101), T(102), T(103)};
        HPX_TEST(detail::datapar_find_first_of<kernel_policy>::call(a.begin(),
                     a.end(), needles.begin(), needles.end(), pred, proj,
                     proj) == a.end());
        HPX_TEST(detail::datapar_find_first_of<kernel_policy>::call(a.begin(),
                     a.end(), needles.begin(), needles.begin(), pred, proj,
                     proj) == a.end());

        for (std::size_t d = 0; d < count; ++d)
        {
            // an element equal to the next one
            if (d + 1 < count)
            {
                T const saved = a[d + 1];
                a[d + 1] = a[d];
                HPX_TEST(detail::datapar_adjacent_find<kernel_policy>::call(
                             a.begin(), a.end(), pred) ==
                    std::adjacent_find(a.begin(), a.end()));
                a[d + 1] = saved;
            }

            // an element equal to one of the needles, and one after it equal
            // to an earlier needle
            T const saved = a[d];
            a[d] = needles[2];
            if (d + 1 < count)
            {
                a[d + 1] = needles[0];
            }
            auto const expected = std::find_first_of(
                a.begin(), a.end(), needles.begin(), needles.end());
            HPX_TEST(expected == a.begin() + static_cast<std::ptrdiff_t>(d));
            HPX_TEST(detail::datapar_find_first_of<kernel_policy>::call(
                         a.begin(), a.end(), needles.begin(), needles.end(),
                         pred, proj, proj) == expected);
            a[d] = saved;
            if (d + 1 < count)
            {
                a[d + 1] = value_of<T>(d + 1);
            }
        }
    }
}

///////////////////////////////////////////////////////////////////////////////
// a sentinel of another type than the iterator
struct int_sentinel
{
    int const* end;

    friend bool operator==(int const* it, int_sentinel s) noexcept
    {
        return it == s.end;
    }
    friend std::ptrdiff_t operator-(int_sentinel s, int const* it) noexcept
    {
        return s.end - it;
    }
    friend std::ptrdiff_t operator-(int const* it, int_sentinel s) noexcept
    {
        return it - s.end;
    }
};

// the algorithms against std::adjacent_find and std::find_first_of
template <typename ExPolicy, typename T>
void test_algorithms(ExPolicy&& policy, std::size_t const size)
{
    std::vector<T> a = distinct_values<T>(size);

    // adjacent_find
    for (std::size_t d : {std::size_t(0), size / 3, size / 2, size - 2})
    {
        // (size - 2 wraps around for the shortest ranges)
        if (size < 2 || d >= size - 1)
            continue;

        T const saved = a[d + 1];
        a[d + 1] = a[d];
        auto const expected = std::adjacent_find(a.begin(), a.end());
        HPX_TEST(hpx::adjacent_find(policy, a.begin(), a.end()) == expected);
        HPX_TEST(hpx::ranges::adjacent_find(policy, a) == expected);

        // the predicates the kernel takes the place of
        HPX_TEST(hpx::adjacent_find(policy, a.begin(), a.end(),
                     std::equal_to<T>()) == expected);
        HPX_TEST(hpx::ranges::adjacent_find(
                     policy, a, std::ranges::equal_to()) == expected);

        // predicates and projections the vectorpack policies call with packs
        auto const twice = [](auto const& x) { return x + x; };
        auto const equal = [](auto const& x, auto const& y) { return x == y; };
        HPX_TEST(
            hpx::ranges::adjacent_find(policy, a, equal, twice) == expected);
        a[d + 1] = saved;
    }
    HPX_TEST(hpx::adjacent_find(policy, a.begin(), a.end()) == a.end());

    // == of floating point compares as the scalar loop does: NaN is never
    // equal, -0.0 equals +0.0
    if constexpr (std::is_floating_point_v<T>)
    {
        if (size >= 2)
        {
            std::size_t const d = size / 2 - 1;
            T const saved0 = a[d];
            T const saved1 = a[d + 1];
            a[d] = std::numeric_limits<T>::quiet_NaN();
            a[d + 1] = std::numeric_limits<T>::quiet_NaN();
            HPX_TEST(hpx::adjacent_find(policy, a.begin(), a.end()) == a.end());

            a[d] = T(-0.0);
            a[d + 1] = T(0.0);
            HPX_TEST(hpx::adjacent_find(policy, a.begin(), a.end()) ==
                a.begin() + static_cast<std::ptrdiff_t>(d));
            a[d] = saved0;
            a[d + 1] = saved1;
        }
    }

    // find_first_of
    std::vector<T> const needles = {T(103), T(102), T(101)};
    for (std::size_t d : {std::size_t(0), size / 3, size / 2, size - 1})
    {
        if (d >= size)
            continue;

        T const saved = a[d];
        a[d] = needles[d % 3];
        auto const expected = std::find_first_of(
            a.begin(), a.end(), needles.begin(), needles.end());
        HPX_TEST(hpx::find_first_of(policy, a.begin(), a.end(), needles.begin(),
                     needles.end()) == expected);
        HPX_TEST(hpx::ranges::find_first_of(policy, a, needles) == expected);

        // the predicates the kernel takes the place of
        HPX_TEST(hpx::find_first_of(policy, a.begin(), a.end(), needles.begin(),
                     needles.end(), std::equal_to<T>()) == expected);
        HPX_TEST(hpx::ranges::find_first_of(
                     policy, a, needles, std::ranges::equal_to()) == expected);

        // predicates and projections the vectorpack policies call with packs
        auto const twice = [](auto const& x) { return x + x; };
        auto const equal = [](auto const& x, auto const& y) { return x == y; };
        HPX_TEST(hpx::ranges::find_first_of(
                     policy, a, needles, equal, twice, twice) == expected);

        auto const greater = [](auto const& x, auto const& y) { return x > y; };
        HPX_TEST(hpx::find_first_of(policy, a.begin(), a.end(), needles.begin(),
                     needles.end(), greater) ==
            std::find_first_of(
                a.begin(), a.end(), needles.begin(), needles.end(), greater));
        a[d] = saved;
    }
    HPX_TEST(hpx::find_first_of(policy, a.begin(), a.end(), needles.begin(),
                 needles.end()) == a.end());
    HPX_TEST(hpx::find_first_of(policy, a.begin(), a.end(), needles.begin(),
                 needles.begin()) == a.end());
}

// ranges that end with a sentinel of another type
template <typename ExPolicy>
void test_sentinels(ExPolicy&& policy, std::size_t const size)
{
    std::vector<int> a = distinct_values<int>(size);
    std::vector<int> const needles = {103, 102};
    int const* first = a.data();
    int_sentinel const last{a.data() + size};

    HPX_TEST(hpx::ranges::adjacent_find(policy, first, last) == first + size);
    HPX_TEST(hpx::ranges::find_first_of(policy, first, last, needles.begin(),
                 needles.end()) == first + size);
    if (size >= 2)
    {
        a[size - 1] = a[size - 2];
        HPX_TEST(hpx::ranges::adjacent_find(policy, first, last) ==
            first + size - 2);
        a[size - 1] = 102;
        HPX_TEST(hpx::ranges::find_first_of(policy, first, last,
                     needles.begin(), needles.end()) == first + size - 1);
    }
}

template <typename T>
void test_algorithms_all(std::size_t const size)
{
    using namespace hpx::execution;
    constexpr std::size_t lanes = lanes_of<T>;

    test_algorithms<sequenced_policy const&, T>(seq, size);
    test_algorithms<parallel_policy const&, T>(par, size);
    test_algorithms<parallel_unsequenced_policy const&, T>(par_unseq, size);

    // parts that start at different alignments
    auto const chunked =
        par.with(hpx::execution::experimental::static_chunk_size(lanes + 3),
            hpx::execution::experimental::num_cores(4));
    test_algorithms<decltype(chunked) const&, T>(chunked, size);

    // the vectorpack policies compare packs instead
    test_algorithms<simd_policy const&, T>(simd, size);
    test_algorithms<par_simd_policy const&, T>(par_simd, size);

    // with packs of a given number of lanes (the needles too)
    test_algorithms<fixed_size_simd_policy<2> const&, T>(
        fixed_size_simd<2>, size);
    test_algorithms<par_fixed_size_simd_policy<2> const&, T>(
        par_fixed_size_simd<2>, size);
}

int hpx_main()
{
    test_kernels<int>();
    test_kernels<std::uint8_t>();
    test_kernels<double>();

    for (std::size_t size : {std::size_t(0), std::size_t(1), std::size_t(37),
             std::size_t(1000), std::size_t(100003)})
    {
        test_algorithms_all<int>(size);
        test_algorithms_all<double>(size);
        test_algorithms_all<std::uint8_t>(size);

        using namespace hpx::execution;
        test_sentinels(seq, size);
        test_sentinels(par, size);
        test_sentinels(simd, size);
        test_sentinels(par_simd, size);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
