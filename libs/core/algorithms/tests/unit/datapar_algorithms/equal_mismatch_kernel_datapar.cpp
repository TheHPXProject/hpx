//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// equal and mismatch called with the policies other than the vectorpack ones
// run the datapar kernels with to_simd(policy) where the result can't differ
// from the scalar algorithm (datapar_equality_applies). Check which calls do,
// and the results of the algorithms against std::equal and std::mismatch.
// (With the emulation, these policies keep the scalar loops.)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T,
    typename Pred = hpx::parallel::detail::equal_to,
    typename Proj = hpx::identity,
    typename Iter1 = typename std::vector<T>::iterator, typename Iter2 = Iter1>
constexpr bool kernel = detail::datapar_equality_applies<ExPolicy, Iter1, Iter2,
    Pred, Proj, Proj>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the scalar algorithm
static_assert(!kernel<seq_policy, int>);
static_assert(!kernel<par_policy, double>);
#elif defined(HPX_HAVE_DATAPAR)
// all other backends have fast pack operations
static_assert(kernel<seq_policy, int>);
static_assert(kernel<par_policy, double>);
static_assert(kernel<par_unseq_policy, std::uint8_t>);
static_assert(kernel<seq_policy, float, std::equal_to<>>);
static_assert(kernel<seq_policy, int, std::equal_to<int>>);
static_assert(kernel<par_policy, std::int64_t, std::ranges::equal_to>);
static_assert(kernel<seq_policy, int, std::equal_to<>, std::identity>);
static_assert(
    kernel<seq_policy, int, std::equal_to<>, hpx::identity, int const*, int*>);
static_assert(
    kernel<std::decay_t<decltype(hpx::execution::par(hpx::execution::task))>,
        int>);
static_assert(detail::datapar_equality_applies_zip_v<seq_policy,
    hpx::util::zip_iterator<int*, int const*>, std::equal_to<>>);

// the other comparisons HPX knows are replaced as well
static_assert(kernel<seq_policy, int, std::not_equal_to<>>);
static_assert(kernel<par_policy, double, std::less<double>>);
static_assert(detail::datapar_equality_applies_zip_v<seq_policy,
    hpx::util::zip_iterator<int*, int*>, std::not_equal_to<>>);
#endif

// the policies whose kernels the others run; par and par_unseq keep their
// executor (a shared_suspending_fork_join_executor with
// HPX_WITH_SUSPENDING_FORK_JOIN_EXECUTOR_AS_DEFAULT=ON)
using par_kernel_policy = std::decay_t<decltype(hpx::execution::par_simd.on(
    hpx::execution::par.executor()))>;

static_assert(
    std::is_same_v<detail::datapar_kernel_policy_t<seq_policy>, simd_policy>);
static_assert(std::is_same_v<detail::datapar_kernel_policy_t<par_policy>,
    par_kernel_policy>);
static_assert(std::is_same_v<detail::datapar_kernel_policy_t<par_unseq_policy>,
    par_kernel_policy>);
static_assert(
    std::is_same_v<detail::datapar_kernel_policy_t<simd_policy>, simd_policy>);

// the vectorpack policies call the predicate with packs instead
static_assert(!kernel<simd_policy, int>);
static_assert(!kernel<par_simd_policy, int>);

// not for value types the backends don't put into packs, for different value
// types, for predicates that aren't known comparisons of the value type or
// marked with hpx::simd_safe, for projections,
// for ranges that aren't contiguous and for volatile elements
static_assert(!kernel<seq_policy, bool>);
static_assert(!kernel<seq_policy, long double>);
static_assert(!kernel<seq_policy, int, std::equal_to<>, hpx::identity,
    std::vector<int>::iterator, std::vector<long long>::iterator>);
static_assert(!kernel<seq_policy, int, std::equal_to<long>>);
static_assert(!kernel<seq_policy, double, std::equal_to<int>>);
static_assert(!kernel<seq_policy, int, bool (*)(int, int)>);
static_assert(!kernel<seq_policy, int, std::equal_to<>, int (*)(int)>);
static_assert(!kernel<seq_policy, int, std::equal_to<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(
    !kernel<seq_policy, int, std::equal_to<>, hpx::identity, int volatile*>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
T value_of(std::size_t i)
{
    return static_cast<T>(i % 100 + 1);
}

template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T, 0>>;

// all counts up to a few packs, a difference at every position, ranges that
// are aligned alike and differently
template <typename ExPolicy, typename T>
void test_positions(ExPolicy&& policy)
{
    constexpr std::size_t lanes = lanes_of<T>;
    std::size_t const max_count = 4 * lanes + 3;

    std::vector<T> a(max_count + lanes), b(max_count + lanes);
    for (std::size_t offset1 = 0; offset1 != lanes; ++offset1)
    {
        for (std::size_t offset2 : {std::size_t(0), lanes - 1})
        {
            auto const p1 = a.begin() + static_cast<std::ptrdiff_t>(offset1);
            auto const p2 = b.begin() + static_cast<std::ptrdiff_t>(offset2);
            for (std::size_t count = 0; count <= max_count; ++count)
            {
                auto const n = static_cast<std::ptrdiff_t>(count);
                for (std::ptrdiff_t i = 0; i != n; ++i)
                {
                    p1[i] = value_of<T>(static_cast<std::size_t>(i));
                    p2[i] = value_of<T>(static_cast<std::size_t>(i));
                }
                HPX_TEST(hpx::equal(policy, p1, p1 + n, p2));
                HPX_TEST(hpx::mismatch(policy, p1, p1 + n, p2).first == p1 + n);

                for (std::ptrdiff_t d = 0; d != n; ++d)
                {
                    p2[d] = static_cast<T>(p2[d] + 1);
                    HPX_TEST(!hpx::equal(policy, p1, p1 + n, p2, p2 + n));
                    HPX_TEST(
                        hpx::mismatch(policy, p1, p1 + n, p2).first == p1 + d);
                    p2[d] = value_of<T>(static_cast<std::size_t>(d));
                }
            }
        }
    }
}

// == of floating point compares as the scalar loop does: NaN is never equal,
// -0.0 equals +0.0
template <typename ExPolicy, typename T>
void test_floating_point(ExPolicy&& policy)
{
    std::size_t const count = 3 * lanes_of<T> + 1;
    for (std::size_t d = 0; d != count; ++d)
    {
        std::vector<T> a(count, T(1)), b(count, T(1));
        a[d] = T(-0.0);
        b[d] = T(0.0);
        HPX_TEST(hpx::equal(policy, a.begin(), a.end(), b.begin()));

        a[d] = std::numeric_limits<T>::quiet_NaN();
        b[d] = std::numeric_limits<T>::quiet_NaN();
        HPX_TEST(!hpx::equal(policy, a.begin(), a.end(), b.begin()));
        HPX_TEST(hpx::mismatch(policy, a.begin(), a.end(), b.begin()).first ==
            a.begin() + static_cast<std::ptrdiff_t>(d));
    }
}

///////////////////////////////////////////////////////////////////////////////
// the algorithms against std::equal and std::mismatch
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

    std::vector<std::size_t> positions = {0, size / 3, size / 2, size - 1};
    for (std::size_t d : positions)
    {
        if (d >= size)
            continue;

        b[d] = static_cast<T>(b[d] + 1);
        auto const b_end = b.begin() + static_cast<std::ptrdiff_t>(size);

        HPX_TEST_EQ(hpx::equal(policy, a.begin(), a.end(), b.begin()),
            std::equal(a.begin(), a.end(), b.begin()));
        HPX_TEST_EQ(hpx::equal(policy, a.begin(), a.end(), b.begin(), b_end),
            std::equal(a.begin(), a.end(), b.begin(), b_end));
        HPX_TEST_EQ(
            hpx::ranges::equal(policy, a, std::vector<T>(b.begin(), b_end)),
            std::equal(a.begin(), a.end(), b.begin(), b_end));

        auto const expected = std::mismatch(a.begin(), a.end(), b.begin());
        auto const r1 = hpx::mismatch(policy, a.begin(), a.end(), b.begin());
        HPX_TEST(r1.first == expected.first);
        HPX_TEST(r1.second == expected.second);

        auto const r2 =
            hpx::mismatch(policy, a.begin(), a.end(), b.begin(), b_end);
        HPX_TEST(r2.first == expected.first);
        HPX_TEST(r2.second == expected.second);

        b[d] = value_of<T>(d);
    }

    // equal ranges, and ranges of different lengths
    auto const b_end = b.begin() + static_cast<std::ptrdiff_t>(size);
    HPX_TEST(hpx::equal(policy, a.begin(), a.end(), b.begin()));
    HPX_TEST(hpx::equal(policy, a.begin(), a.end(), b.begin(), b_end));
    HPX_TEST(!hpx::equal(policy, a.begin(), a.end(), b.begin(), b.end()));
    if (size != 0)
    {
        HPX_TEST(!hpx::equal(policy, a.begin(), a.end(), b.begin() + 1, b_end));
    }

    auto const r3 =
        hpx::mismatch(policy, a.begin(), a.end(), b.begin(), b.end());
    HPX_TEST(r3.first == a.end());
    HPX_TEST(r3.second == b_end);

    auto const r4 =
        hpx::mismatch(policy, b.begin(), b.end(), a.begin(), a.end());
    HPX_TEST(r4.first == b_end);
    HPX_TEST(r4.second == a.end());

    // the predicates the kernel takes the place of (the vectorpack policies
    // replace them by one that compares packs)
    HPX_TEST(hpx::equal(
        policy, a.begin(), a.end(), b.begin(), b_end, std::equal_to<T>()));
    HPX_TEST(hpx::equal(
        policy, a.begin(), a.end(), b.begin(), b_end, std::ranges::equal_to()));
    HPX_TEST(hpx::ranges::equal(
        policy, a, std::vector<T>(b.begin(), b_end), std::equal_to<>()));

    auto const r5 = hpx::mismatch(
        policy, a.begin(), a.end(), b.begin(), b.end(), std::equal_to<T>());
    HPX_TEST(r5.first == a.end());
    HPX_TEST(r5.second == b_end);
}

template <typename T>
void test_algorithms_all(std::size_t const size)
{
    using namespace hpx::execution;
    using V = hpx::parallel::traits::vector_pack_type_t<T, 0>;
    constexpr std::size_t lanes = hpx::parallel::traits::vector_pack_size_v<V>;

    test_algorithms<sequenced_policy const&, T>(seq, size);
    test_algorithms<parallel_policy const&, T>(par, size);
    test_algorithms<parallel_unsequenced_policy const&, T>(par_unseq, size);

    // parts that start at different alignments
    auto const chunked =
        par.with(hpx::execution::experimental::static_chunk_size(lanes + 3),
            hpx::execution::experimental::num_cores(4));
    test_algorithms<decltype(chunked) const&, T>(chunked, size);

    // the vectorpack policies call the predicate with packs instead
    test_algorithms<simd_policy const&, T>(simd, size);
    test_algorithms<par_simd_policy const&, T>(par_simd, size);
}

///////////////////////////////////////////////////////////////////////////////
// A sentinel that ends a range at its first zero and counts how often it is
// compared: the scalar loops stop where the shorter range ends, the kernels
// would measure both ranges first, so ranges with such sentinels keep the
// scalar loops.
struct zero_sentinel
{
    static inline std::size_t compares = 0;

    friend bool operator==(int const* it, zero_sentinel) noexcept
    {
        ++compares;
        return *it == 0;
    }
};

static_assert(std::sentinel_for<zero_sentinel, int const*>);
static_assert(!std::sized_sentinel_for<zero_sentinel, int const*>);

// (ranges::equal takes such sentinels only without a policy, as seq)
void test_unsized_sentinels()
{
    std::vector<int> const a(1, 1);
    std::vector<int> b(100000, 1);
    b.back() = 0;

    int const* const first1 = a.data();
    int const* const first2 = b.data();

    zero_sentinel::compares = 0;
    auto const result = hpx::ranges::mismatch(
        hpx::execution::seq, first1, first1, first2, zero_sentinel{});
    HPX_TEST(result.in1 == first1);
    HPX_TEST(result.in2 == first2);
    HPX_TEST_LTE(zero_sentinel::compares, static_cast<std::size_t>(1));

    zero_sentinel::compares = 0;
    HPX_TEST(!hpx::ranges::equal(first1, first1, first2, zero_sentinel{}));
    HPX_TEST_LTE(zero_sentinel::compares, static_cast<std::size_t>(2));
}

int hpx_main()
{
    using namespace hpx::execution;

    test_unsized_sentinels();

    test_positions<sequenced_policy const&, int>(seq);
    test_positions<sequenced_policy const&, std::uint8_t>(seq);
    test_positions<sequenced_policy const&, std::int64_t>(seq);
    test_positions<sequenced_policy const&, double>(seq);
    test_positions<parallel_policy const&, int>(par);
    test_positions<simd_policy const&, int>(simd);

    test_floating_point<sequenced_policy const&, float>(seq);
    test_floating_point<sequenced_policy const&, double>(seq);
    test_floating_point<parallel_policy const&, double>(par);
    test_floating_point<simd_policy const&, double>(simd);

    for (std::size_t size : {std::size_t(0), std::size_t(1), std::size_t(37),
             std::size_t(1000), std::size_t(100003)})
    {
        test_algorithms_all<int>(size);
        test_algorithms_all<double>(size);
        test_algorithms_all<std::uint8_t>(size);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
