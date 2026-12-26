//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// find and find_end called with the policies other than the vectorpack ones
// search with the native pack where the result can't differ from the scalar
// algorithm (datapar_find_applies, datapar_equality_applies). Check which
// calls do, the kernels themselves (run directly, so that the emulation, where
// these policies keep the scalar loops, tests them too), and the results of
// the algorithms against std::find and std::find_end.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename V, typename T = V,
    typename Proj = hpx::identity,
    typename Iter = typename std::vector<V>::iterator>
constexpr bool find_kernel =
    detail::datapar_find_applies<ExPolicy, Iter, T, Proj>();

template <typename ExPolicy, typename T,
    typename Pred = hpx::parallel::detail::equal_to,
    typename Proj = hpx::identity,
    typename Iter1 = typename std::vector<T>::iterator, typename Iter2 = Iter1>
constexpr bool find_end_kernel =
    detail::datapar_find_end_kernel_applies<ExPolicy, Iter1, Iter2, Pred, Proj,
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
static_assert(find_kernel<seq_policy, int>);
static_assert(find_kernel<par_policy, double>);
static_assert(find_kernel<par_unseq_policy, std::uint8_t>);
static_assert(find_kernel<seq_policy, int, int, std::identity>);
static_assert(find_kernel<seq_policy, int, int, hpx::identity, int const*>);

// values that *it == value converts to the value type
#if defined(HPX_HAVE_DATAPAR_DEFAULT_SVE)
// (SVE has packs of the fixed width integers only)
static_assert(find_kernel<seq_policy, long long, int> ==
    std::is_same_v<long long, std::int64_t>);
#else
static_assert(find_kernel<seq_policy, long long, int>);
#endif
static_assert(find_kernel<seq_policy, unsigned, int>);
static_assert(find_kernel<seq_policy, double, float>);
static_assert(find_kernel<seq_policy, double, int>);
static_assert(find_kernel<seq_policy, int, char>);

static_assert(find_end_kernel<seq_policy, int>);
static_assert(find_end_kernel<par_policy, double, std::equal_to<>>);
static_assert(find_end_kernel<seq_policy, int, std::ranges::equal_to>);

// the other comparisons HPX knows are replaced as well
static_assert(find_end_kernel<seq_policy, int, std::not_equal_to<>>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the scalar algorithm
static_assert(!find_kernel<seq_policy, int>);
static_assert(!find_kernel<par_policy, double>);
static_assert(!find_end_kernel<seq_policy, int>);
#endif

// the vectorpack policies compare packs with the value instead
static_assert(!find_kernel<simd_policy, int>);
static_assert(!find_kernel<par_simd_policy, int>);

// find_end with the vectorpack policies takes the kernel, under every
// backend, for the known equality predicates and for the predicates and
// projections that accept packs
static_assert(find_end_kernel<simd_policy, int>);
static_assert(find_end_kernel<par_simd_policy, double, std::equal_to<>>);
static_assert(find_end_kernel<simd_policy, int, std::ranges::equal_to>);
static_assert(find_end_kernel<simd_policy, int, std::not_equal_to<>>);
static_assert(!find_end_kernel<simd_policy, int, bool (*)(int, int)>);
static_assert(
    !find_end_kernel<simd_policy, int, std::equal_to<>, int (*)(int)>);
static_assert(!find_end_kernel<par_simd_policy, int, std::equal_to<>,
    hpx::identity, std::deque<int>::iterator>);
// (the kernel reads volatile elements through pointers to const)
static_assert(!find_end_kernel<simd_policy, int, std::equal_to<>, hpx::identity,
    int volatile*>);

// not for values the scalar comparison converts to a wider type, for value
// types the backends don't put into packs, for projections, for ranges that
// aren't contiguous and for volatile elements
static_assert(!find_kernel<seq_policy, std::uint8_t, int>);
static_assert(!find_kernel<seq_policy, float, double>);
static_assert(!find_kernel<seq_policy, int, long long>);
static_assert(!find_kernel<seq_policy, int, unsigned>);
static_assert(!find_kernel<seq_policy, short, unsigned short>);
static_assert(!find_kernel<seq_policy, double, long double>);
static_assert(!find_kernel<seq_policy, bool>);
static_assert(!find_kernel<seq_policy, long double>);
static_assert(!find_kernel<seq_policy, int, int, int (*)(int)>);
static_assert(!find_kernel<seq_policy, int, int, hpx::identity,
    std::deque<int>::iterator>);
static_assert(!find_kernel<seq_policy, int, int, hpx::identity, int volatile*>);
static_assert(!find_kernel<seq_policy, int, int volatile>);
static_assert(!find_end_kernel<seq_policy, int, bool (*)(int, int)>);
static_assert(!find_end_kernel<seq_policy, int, std::equal_to<>, int (*)(int)>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
T value_of(std::size_t i)
{
    return static_cast<T>(i % 100 + 1);
}

// a few distinct values in a pseudo-random order, so that the needles of
// find_end match at some positions and partially at many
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

template <typename T>
using native_pack = hpx::parallel::traits::vector_pack_type_t<T, 0>;

template <typename T>
constexpr std::size_t lanes_of =
    hpx::parallel::traits::vector_pack_size_v<native_pack<T>>;

// the find_end kernel against std::find_end: all haystack lengths up to a
// few packs, needles of all lengths up to two packs + 1, taken from the
// haystack (so that they match at least once) or not
// the find_end kernel comparing with ==
template <typename T, typename Stop>
std::size_t find_end_kernel_call(T const* first, std::size_t const candidates,
    T const* needle, std::size_t const n, Stop&& stop)
{
    detail::equal_to pred;
    hpx::identity proj;
    return detail::datapar_find_end_kernel<T>::call(
        first, candidates, needle, n, stop, pred, proj, proj);
}

template <typename T>
void test_find_end_kernel()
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

                auto const expected = std::find_end(
                    hay.begin(), hay.end(), needle.begin(), needle.end());
                std::size_t const expected_pos = expected == hay.end() ?
                    candidates :
                    static_cast<std::size_t>(expected - hay.begin());

                HPX_TEST_EQ(find_end_kernel_call(hay.data(), candidates,
                                needle.data(), n, never),
                    expected_pos);
            }
        }
    }

    // stop is asked with the highest position not yet checked
    std::size_t const block = 64 * lanes;
    std::vector<T> c(3 * block, T(1));
    T const needle[] = {T(2), T(3)};
    c[block / 2] = T(2);
    c[block / 2 + 1] = T(3);
    std::size_t const candidates = c.size() - 1;

    HPX_TEST_EQ(find_end_kernel_call(c.data(), candidates, needle, 2, never),
        block / 2);

    auto const always = [](std::size_t) { return true; };
    HPX_TEST_EQ(find_end_kernel_call(c.data(), candidates, needle, 2, always),
        candidates);
}

///////////////////////////////////////////////////////////////////////////////
// A sentinel that supports only ==
template <typename Iter>
struct equality_sentinel
{
    Iter end;

    friend bool operator==(Iter const& it, equality_sentinel const& s)
    {
        return it == s.end;
    }
};

///////////////////////////////////////////////////////////////////////////////
// the algorithms against std::find and std::find_end
template <typename ExPolicy, typename T>
void test_algorithms(ExPolicy&& policy, std::size_t const size)
{
    std::vector<T> a(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        a[i] = value_of<T>(i);
    }

    // find
    T const value = static_cast<T>(101);
    std::vector<std::size_t> positions = {0, size / 3, size / 2, size - 1};
    for (std::size_t d : positions)
    {
        if (d >= size)
            continue;

        a[d] = value;
        auto const expected = std::find(a.begin(), a.end(), value);
        HPX_TEST(hpx::find(policy, a.begin(), a.end(), value) == expected);
        HPX_TEST(hpx::ranges::find(policy, a, value) == expected);

        // a sentinel that can only be compared keeps the scalar loop
        HPX_TEST(
            hpx::ranges::find(policy, a.begin(),
                equality_sentinel<typename std::vector<T>::iterator>{a.end()},
                value) == expected);
        a[d] = value_of<T>(d);
    }
    HPX_TEST(hpx::find(policy, a.begin(), a.end(), value) == a.end());

    // == of floating point compares as the scalar loop does: NaN is never
    // equal, -0.0 equals +0.0
    if constexpr (std::is_floating_point_v<T>)
    {
        if (size != 0)
        {
            a[size / 2] = T(0.0);
            HPX_TEST(hpx::find(policy, a.begin(), a.end(), T(-0.0)) ==
                a.begin() + static_cast<std::ptrdiff_t>(size / 2));

            a[size / 2] = std::numeric_limits<T>::quiet_NaN();
            HPX_TEST(hpx::find(policy, a.begin(), a.end(),
                         std::numeric_limits<T>::quiet_NaN()) == a.end());
            a[size / 2] = value_of<T>(size / 2);
        }
    }

    // values of other types, compared as the scalar comparison does (the
    // vectorpack policies convert the value to the value type instead)
    if constexpr (!hpx::is_vectorpack_execution_policy_v<
                      std::decay_t<ExPolicy>>)
    {
        a.push_back(static_cast<T>(42));
        HPX_TEST(hpx::find(policy, a.begin(), a.end(), 42) ==
            std::find(a.begin(), a.end(), 42));
        HPX_TEST(hpx::find(policy, a.begin(), a.end(), 42 + 256) ==
            std::find(a.begin(), a.end(), 42 + 256));
        HPX_TEST(hpx::find(policy, a.begin(), a.end(), 42.5) ==
            std::find(a.begin(), a.end(), 42.5));
        a.pop_back();
    }

    // find_end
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
            auto const expected = std::find_end(
                hay.begin(), hay.end(), needle.begin(), needle.end());

            HPX_TEST(hpx::find_end(policy, hay.begin(), hay.end(),
                         needle.begin(), needle.end()) == expected);
            HPX_TEST(hpx::ranges::find_end(policy, hay, needle) == expected);

            // a sentinel that can only be compared (the policies other than
            // the vectorpack ones keep the scalar loop)
            HPX_TEST(
                hpx::ranges::find_end(policy, hay.begin(),
                    equality_sentinel<typename std::vector<T>::const_iterator>{
                        hay.end()},
                    needle.begin(), needle.end()) == expected);

            // the predicates the kernel takes the place of (the vectorpack
            // policies replace them by one that compares packs)
            HPX_TEST(
                hpx::find_end(policy, hay.begin(), hay.end(), needle.begin(),
                    needle.end(), std::equal_to<T>()) == expected);
            HPX_TEST(
                hpx::find_end(policy, hay.begin(), hay.end(), needle.begin(),
                    needle.end(), std::ranges::equal_to()) == expected);

            // predicates and projections the vectorpack policies call with
            // packs
            auto const less_equal = [](auto const& a, auto const& b) {
                return a <= b;
            };
            HPX_TEST(hpx::find_end(policy, hay.begin(), hay.end(),
                         needle.begin(), needle.end(), less_equal) ==
                std::find_end(hay.begin(), hay.end(), needle.begin(),
                    needle.end(), less_equal));

            auto const twice = [](auto const& x) { return x + x; };
            auto const equal = [](auto const& a, auto const& b) {
                return a == b;
            };
            HPX_TEST(hpx::ranges::find_end(
                         policy, hay, needle, equal, twice, twice) == expected);
        }
    }

    // a needle that isn't there, an empty one and one longer than the range
    std::vector<T> const absent(3, static_cast<T>(101));
    HPX_TEST(hpx::find_end(policy, hay.begin(), hay.end(), absent.begin(),
                 absent.end()) == hay.end());
    HPX_TEST(hpx::find_end(policy, hay.begin(), hay.end(), absent.begin(),
                 absent.begin()) == hay.end());
    std::vector<T> const longer(size + 1, static_cast<T>(1));
    HPX_TEST(hpx::find_end(policy, hay.begin(), hay.end(), longer.begin(),
                 longer.end()) == hay.end());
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

///////////////////////////////////////////////////////////////////////////////
// find_end with a vectorpack policy calls the predicate with packs of the
// policy's lane count (single elements only for one lane), and at most
// n * (count - n + 1) times, counting a call with packs once: every
// position of a range of ones starts and ends like the needle {1, 2, 1}.
// The packs are those vector_pack_type names for that lane count, which
// can be wider: SVE's fixed size packs always have the native width.
template <typename ExPolicy, typename T>
void test_find_end_predicate_calls(ExPolicy&& policy)
{
    constexpr std::size_t policy_lanes =
        hpx::execution::policy_traits<std::decay_t<ExPolicy>>::num_lanes;
    constexpr std::size_t widest = [] {
        if constexpr (policy_lanes == 0)
        {
            return lanes_of<T>;
        }
        else if constexpr (policy_lanes == 1)
        {
            return std::size_t(1);
        }
        else
        {
            return hpx::parallel::traits::vector_pack_size_v<
                hpx::parallel::traits::vector_pack_type_t<T, policy_lanes>>;
        }
    }();

    std::size_t const count = 4 * lanes_of<T> + 3;
    std::vector<T> const hay(count, T(1));
    std::vector<T> const needle = {T(1), T(2), T(1)};

    // par_simd may call the predicate from several threads
    std::atomic<std::size_t> calls(0);
    // the widest pack the predicate is called with (its type's and its
    // own number of lanes)
    std::atomic<std::size_t> widest_type(1);
    std::atomic<std::size_t> widest_size(1);
    auto const pred = [&calls, &widest_type, &widest_size](
                          auto const& a, auto const& b) {
        using pack_type = std::decay_t<decltype(a)>;
        if constexpr (!std::is_arithmetic_v<pack_type>)
        {
            auto const record = [](std::atomic<std::size_t>& widest_seen,
                                    std::size_t const lanes) {
                std::size_t current = widest_seen.load();
                while (lanes > current &&
                    !widest_seen.compare_exchange_weak(current, lanes))
                {
                }
            };
            record(widest_type,
                hpx::parallel::traits::vector_pack_size_v<pack_type>);
            record(widest_size, hpx::parallel::traits::size(a));
        }
        calls.fetch_add(1, std::memory_order_relaxed);
        return a == b;
    };

    HPX_TEST(hpx::find_end(policy, hay.begin(), hay.end(), needle.begin(),
                 needle.end(), pred) == hay.end());
    // pass char const*: the std::string overload swaps the operands
    std::string const lanes_note =
        " (policy lanes " + std::to_string(policy_lanes) + ")";
    std::string const type_msg =
        "pack type wider than the policy's lanes" + lanes_note;
    std::string const size_msg =
        "pack wider than the policy's lanes" + lanes_note;
    HPX_TEST_LTE_MSG(widest_type.load(), widest, type_msg.c_str());
    HPX_TEST_LTE_MSG(widest_size.load(), widest, size_msg.c_str());
    HPX_TEST_LTE(calls.load(), 3 * (count - 2));
}

///////////////////////////////////////////////////////////////////////////////
// A predicate result for single elements that converts to bool only
// explicitly (the packs give masks)
struct explicit_bool
{
    bool value;

    explicit operator bool() const noexcept
    {
        return value;
    }
};

void test_explicit_bool_results()
{
    using namespace hpx::execution;
    auto const less_than_5 = [](auto const& x) {
        if constexpr (std::is_arithmetic_v<std::decay_t<decltype(x)>>)
        {
            return explicit_bool{x < 5};
        }
        else
        {
            return x < 5;
        }
    };

    std::vector<int> a(1003, 1);
    a[517] = 7;
    HPX_TEST(hpx::find_if_not(simd, a.begin(), a.end(), less_than_5) ==
        a.begin() + 517);
    HPX_TEST(hpx::find_if_not(par_simd, a.begin(), a.end(), less_than_5) ==
        a.begin() + 517);
    HPX_TEST(!hpx::all_of(simd, a.begin(), a.end(), less_than_5));
    HPX_TEST(!hpx::all_of(par_simd, a.begin(), a.end(), less_than_5));

    a[517] = 1;
    HPX_TEST(hpx::all_of(simd, a.begin(), a.end(), less_than_5));
    HPX_TEST(hpx::all_of(par_simd, a.begin(), a.end(), less_than_5));
}

int hpx_main()
{
    using namespace hpx::execution;
    test_find_end_predicate_calls<simd_policy const&, int>(simd);
    test_find_end_predicate_calls<par_simd_policy const&, int>(par_simd);
    test_find_end_predicate_calls<decltype(fixed_size_simd<1>) const&, int>(
        fixed_size_simd<1>);
    test_find_end_predicate_calls<decltype(fixed_size_simd<2>) const&, int>(
        fixed_size_simd<2>);
    test_explicit_bool_results();

    test_find_end_kernel<int>();
    test_find_end_kernel<std::uint8_t>();
    test_find_end_kernel<double>();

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
