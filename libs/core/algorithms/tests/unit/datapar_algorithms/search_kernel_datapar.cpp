//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// search and search_n called with the policies other than the vectorpack ones
// compare with the native pack where the result can't differ from the scalar
// algorithm (datapar_search_applies, datapar_search_n_applies). Check which
// calls do, the search kernel itself (run directly, so that the emulation,
// where these policies keep the scalar loops, tests it too), and the results
// of the algorithms against std::search and std::search_n.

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
    typename Iter1 = typename std::vector<T>::iterator, typename Iter2 = Iter1>
constexpr bool search_kernel =
    detail::datapar_search_applies<ExPolicy, Iter1, Iter2, Pred, Proj, Proj>();

template <typename ExPolicy, typename T, typename V = T,
    typename Pred = hpx::parallel::detail::equal_to,
    typename Proj = hpx::identity,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool search_n_kernel =
    detail::datapar_search_n_applies<ExPolicy, Iter, V, Pred, Proj>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(search_kernel<seq_policy, int>);
static_assert(search_kernel<par_policy, double, std::equal_to<>>);
static_assert(search_kernel<par_unseq_policy, std::uint8_t,
    std::ranges::equal_to, std::identity>);

static_assert(search_n_kernel<seq_policy, int>);
static_assert(search_n_kernel<par_policy, double, double, std::equal_to<>>);
static_assert(search_n_kernel<seq_policy, int, int, std::equal_to<int>>);

// values that *it == value converts to the value type
#if defined(HPX_HAVE_DATAPAR_DEFAULT_SVE)
// (SVE has packs of the fixed width integers only)
static_assert(search_n_kernel<seq_policy, long long, int> ==
    std::is_same_v<long long, std::int64_t>);
#else
static_assert(search_n_kernel<seq_policy, long long, int>);
#endif
static_assert(search_n_kernel<seq_policy, double, float>);

// the other comparisons HPX knows are replaced as well
static_assert(search_kernel<seq_policy, int, std::not_equal_to<>>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the scalar algorithm
static_assert(!search_kernel<seq_policy, int>);
static_assert(!search_n_kernel<seq_policy, int>);
#endif

// search with the vectorpack policies takes the kernel, under every backend,
// for the known equality predicates and for the predicates and projections
// that accept packs
static_assert(search_kernel<simd_policy, int>);
static_assert(search_kernel<par_simd_policy, double, std::equal_to<>>);
static_assert(search_kernel<simd_policy, int, std::not_equal_to<>>);
static_assert(!search_kernel<simd_policy, int, bool (*)(int, int)>);
static_assert(!search_kernel<par_simd_policy, int, std::equal_to<>,
    hpx::identity, std::deque<int>::iterator>);

// search_n with the vectorpack policies keeps its own condition
static_assert(!search_n_kernel<simd_policy, int>);

// not for predicates that aren't known comparisons or marked with
// hpx::simd_safe (search_n: that aren't ==), for projections, for values the
// scalar
// comparison converts to a wider type, for value types the backends don't
// put into packs, for ranges that aren't contiguous and for volatile elements
static_assert(!search_kernel<seq_policy, int, bool (*)(int, int)>);
static_assert(!search_kernel<seq_policy, int, std::equal_to<>, int (*)(int)>);
static_assert(!search_kernel<seq_policy, int, std::equal_to<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(!search_kernel<seq_policy, int, std::equal_to<>, hpx::identity,
    std::vector<int>::iterator, std::vector<long long>::iterator>);
static_assert(!search_n_kernel<seq_policy, int, int, std::not_equal_to<>>);
static_assert(!search_n_kernel<seq_policy, int, int, std::equal_to<long long>>);
static_assert(
    !search_n_kernel<seq_policy, int, int, std::equal_to<>, int (*)(int)>);
static_assert(!search_n_kernel<seq_policy, std::uint8_t, int>);
static_assert(!search_n_kernel<seq_policy, float, double>);
static_assert(!search_n_kernel<seq_policy, bool>);
static_assert(!search_n_kernel<seq_policy, long double>);
static_assert(!search_n_kernel<seq_policy, int, int, std::equal_to<>,
    hpx::identity, std::deque<int>::iterator>);
static_assert(!search_n_kernel<seq_policy, int, int, std::equal_to<>,
    hpx::identity, int volatile*>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
using native_pack = hpx::parallel::traits::vector_pack_type_t<T, 0>;

template <typename T>
constexpr std::size_t lanes_of =
    hpx::parallel::traits::vector_pack_size_v<native_pack<T>>;

// a few distinct values in a pseudo-random order, so that the needles match
// at some positions and partially at many
template <typename T>
std::vector<T> few_values(std::size_t const count, std::uint32_t seed)
{
    std::vector<T> v(count);
    for (std::size_t i = 0; i != count; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        v[i] = static_cast<T>((seed >> 16) % 3 + 1);
    }
    return v;
}

// the search kernel comparing with ==
template <typename T, typename Stop>
std::size_t search_kernel_call(T const* first, std::size_t const candidates,
    T const* needle, std::size_t const n, Stop&& stop)
{
    detail::equal_to pred;
    hpx::identity proj;
    return detail::datapar_find_end_kernel<T>::first_match(
        first, candidates, needle, n, stop, pred, proj, proj);
}

// the search kernel against std::search: all haystack lengths up to a few
// packs, needles of all lengths up to two packs + 1, taken from the haystack
// (so that they match at least once) or not
template <typename T>
void test_search_kernel()
{
    constexpr std::size_t lanes = lanes_of<T>;
    auto const never = [](std::size_t) { return false; };

    for (std::size_t count = 1; count <= 5 * lanes + 3; ++count)
    {
        std::vector<T> const hay =
            few_values<T>(count, static_cast<std::uint32_t>(count));
        for (std::size_t n = 1; n <= (std::min) (count, 2 * lanes + 1); ++n)
        {
            std::size_t const candidates = count - n + 1;
            for (std::size_t from :
                {std::size_t(0), candidates / 2, candidates - 1, count})
            {
                std::vector<T> needle;
                if (from < candidates)
                {
                    needle.assign(
                        hay.begin() + static_cast<std::ptrdiff_t>(from),
                        hay.begin() + static_cast<std::ptrdiff_t>(from + n));
                }
                else
                {
                    needle =
                        few_values<T>(n, static_cast<std::uint32_t>(n + 7));
                }

                auto const expected = std::search(
                    hay.begin(), hay.end(), needle.begin(), needle.end());
                std::size_t const expected_pos = expected == hay.end() ?
                    candidates :
                    static_cast<std::size_t>(expected - hay.begin());

                HPX_TEST_EQ(search_kernel_call(hay.data(), candidates,
                                needle.data(), n, never),
                    expected_pos);
            }
        }
    }

    // stop is asked with the lowest position not yet checked
    std::size_t const block = 64 * lanes;
    std::vector<T> c(3 * block, T(1));
    T const needle[] = {T(2), T(3)};
    c[2 * block + block / 2] = T(2);
    c[2 * block + block / 2 + 1] = T(3);
    std::size_t const candidates = c.size() - 1;

    HPX_TEST_EQ(search_kernel_call(c.data(), candidates, needle, 2, never),
        2 * block + block / 2);

    auto const always = [](std::size_t) { return true; };
    HPX_TEST_EQ(search_kernel_call(c.data(), candidates, needle, 2, always),
        candidates);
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

// the algorithms against std::search and std::search_n
template <typename ExPolicy, typename T>
void test_algorithms(ExPolicy&& policy, std::size_t const size)
{
    // search
    std::vector<T> const hay = few_values<T>(size, 17);
    for (std::size_t n :
        {std::size_t(1), std::size_t(2), std::size_t(5), std::size_t(19)})
    {
        if (n > size)
            continue;

        for (std::size_t from : {std::size_t(0), size / 2, size - n})
        {
            std::vector<T> const needle(
                hay.begin() + static_cast<std::ptrdiff_t>(from),
                hay.begin() + static_cast<std::ptrdiff_t>(from + n));
            auto const expected = std::search(
                hay.begin(), hay.end(), needle.begin(), needle.end());

            HPX_TEST(hpx::search(policy, hay.begin(), hay.end(), needle.begin(),
                         needle.end()) == expected);
            HPX_TEST(hpx::ranges::search(policy, hay, needle) == expected);

            // the predicates the kernel takes the place of
            HPX_TEST(hpx::search(policy, hay.begin(), hay.end(), needle.begin(),
                         needle.end(), std::equal_to<T>()) == expected);
            HPX_TEST(hpx::search(policy, hay.begin(), hay.end(), needle.begin(),
                         needle.end(), std::ranges::equal_to()) == expected);

            // predicates and projections the vectorpack policies call with
            // packs
            auto const less_equal = [](auto const& a, auto const& b) {
                return a <= b;
            };
            HPX_TEST(hpx::search(policy, hay.begin(), hay.end(), needle.begin(),
                         needle.end(), less_equal) ==
                std::search(hay.begin(), hay.end(), needle.begin(),
                    needle.end(), less_equal));

            auto const twice = [](auto const& x) { return x + x; };
            auto const equal = [](auto const& a, auto const& b) {
                return a == b;
            };
            HPX_TEST(hpx::ranges::search(
                         policy, hay, needle, equal, twice, twice) == expected);
        }
    }

    // a needle that isn't there, an empty one and one longer than the range
    std::vector<T> const absent(3, static_cast<T>(101));
    HPX_TEST(hpx::search(policy, hay.begin(), hay.end(), absent.begin(),
                 absent.end()) == hay.end());
    HPX_TEST(hpx::search(policy, hay.begin(), hay.end(), absent.begin(),
                 absent.begin()) == hay.begin());
    std::vector<T> const longer(size + 1, static_cast<T>(1));
    HPX_TEST(hpx::search(policy, hay.begin(), hay.end(), longer.begin(),
                 longer.end()) == hay.end());

    // search_n: runs of the value of all lengths up to a few packs
    std::vector<T> a(size, T(1));
    T const value = T(2);
    for (std::size_t run :
        {std::size_t(1), std::size_t(3), std::size_t(2 * lanes_of<T> + 1)})
    {
        if (run > size)
            continue;

        for (std::size_t at : {std::size_t(0), size / 3, size - run})
        {
            // (the run in the middle may not fit where packs are wide)
            if (at + run > size)
                continue;

            std::fill_n(
                a.begin() + static_cast<std::ptrdiff_t>(at), run, value);
            for (std::size_t count : {std::size_t(1), run, run + 1})
            {
                auto const expected =
                    std::search_n(a.begin(), a.end(), count, value);
                HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), count,
                             value) == expected);
                HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), count, value,
                             std::equal_to<T>()) == expected);
                HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), count, value,
                             std::ranges::equal_to()) == expected);
            }
            std::fill_n(a.begin() + static_cast<std::ptrdiff_t>(at), run, T(1));
        }
    }
    HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), 1, value) == a.end());
    HPX_TEST(
        hpx::search_n(policy, a.begin(), a.end(), size + 1, T(1)) == a.end());

    // values of other types, compared as the scalar comparison does
    if constexpr (!hpx::is_vectorpack_execution_policy_v<
                      std::decay_t<ExPolicy>>)
    {
        if (size != 0)
        {
            a[size / 2] = static_cast<T>(42);
            HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), 1, 42) ==
                std::search_n(a.begin(), a.end(), 1, 42));
            HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), 1, 42 + 256) ==
                std::search_n(a.begin(), a.end(), 1, 42 + 256));
            HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), 1, 42.5) ==
                std::search_n(a.begin(), a.end(), 1, 42.5));
            a[size / 2] = T(1);
        }
    }

    // == of floating point compares as the scalar loop does: NaN is never
    // equal, -0.0 equals +0.0
    if constexpr (std::is_floating_point_v<T>)
    {
        if (size >= 2)
        {
            std::size_t const d = size / 2 - 1;
            a[d] = std::numeric_limits<T>::quiet_NaN();
            a[d + 1] = std::numeric_limits<T>::quiet_NaN();
            HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), 2,
                         std::numeric_limits<T>::quiet_NaN()) == a.end());

            a[d] = T(-0.0);
            a[d + 1] = T(0.0);
            HPX_TEST(hpx::search_n(policy, a.begin(), a.end(), 2, T(0.0)) ==
                a.begin() + static_cast<std::ptrdiff_t>(d));
            a[d] = T(1);
            a[d + 1] = T(1);

            std::vector<T> const zeros = {T(-0.0), T(0.0)};
            std::vector<T> b(size, T(1));
            b[d] = T(0.0);
            b[d + 1] = T(-0.0);
            HPX_TEST(
                hpx::search(policy, b.begin(), b.end(), zeros.begin(),
                    zeros.end()) == b.begin() + static_cast<std::ptrdiff_t>(d));
        }
    }
}

// ranges that end with a sentinel of another type
template <typename ExPolicy>
void test_sentinels(ExPolicy&& policy, std::size_t const size)
{
    std::vector<int> a(size, 1);
    std::vector<int> const needle = {2, 3};
    int const* first = a.data();
    int_sentinel const last{a.data() + size};

    HPX_TEST(hpx::ranges::search(policy, first, last, needle.begin(),
                 needle.end()) == first + size);
    if (size >= 2)
    {
        a[size - 2] = 2;
        a[size - 1] = 3;
        HPX_TEST(hpx::ranges::search(policy, first, last, needle.begin(),
                     needle.end()) == first + size - 2);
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
}

int hpx_main()
{
    test_search_kernel<int>();
    test_search_kernel<std::uint8_t>();
    test_search_kernel<double>();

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
