//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// min_element, max_element and minmax_element called with the policies other
// than the vectorpack ones walk the range in native packs where the result
// can't differ from the scalar algorithm (datapar_min_max_element_applies).
// Check which calls do, the kernels themselves (run directly, so that the
// emulation, where these policies keep the scalar loops, tests them too), and
// the results of the algorithms against std::min_element, std::max_element
// and std::minmax_element.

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
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T,
    typename F = hpx::parallel::detail::less, typename Proj = hpx::identity,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool min_max_kernel =
    detail::datapar_min_max_element_applies<ExPolicy, Iter, F, Proj>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

inline constexpr auto pack_less = [](auto const& a, auto const& b) {
    return a < b;
};

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(min_max_kernel<seq_policy, int>);
static_assert(min_max_kernel<par_policy, double, std::less<>>);
static_assert(min_max_kernel<par_unseq_policy, std::uint8_t, std::ranges::less,
    std::identity>);
static_assert(min_max_kernel<seq_policy, int, std::less<int>>);
static_assert(min_max_kernel<seq_policy, float, std::greater<float>>);
static_assert(
    min_max_kernel<seq_policy, int, std::less<>, hpx::identity, int const*>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the scalar algorithm
static_assert(!min_max_kernel<seq_policy, int>);
static_assert(!min_max_kernel<par_policy, double, std::less<>>);
#endif

// the vectorpack policies take the kernel, under every backend, for the
// known comparators and for comparators and projections that accept packs
static_assert(min_max_kernel<simd_policy, int>);
static_assert(min_max_kernel<par_simd_policy, double, std::less<double>>);
static_assert(min_max_kernel<simd_policy, int, decltype(pack_less)>);
static_assert(!min_max_kernel<simd_policy, int, bool (*)(int, int)>);
static_assert(!min_max_kernel<par_simd_policy, int, std::less<>, hpx::identity,
    std::deque<int>::iterator>);

// with a given number of lanes, except for one lane (the scalar loop)
static_assert(min_max_kernel<hpx::execution::fixed_size_simd_policy<2>, int>);
static_assert(!min_max_kernel<hpx::execution::fixed_size_simd_policy<1>, int>);
static_assert(!min_max_kernel<hpx::execution::fixed_size_simd_policy<1>, int,
    decltype(pack_less)>);

// not for other comparators, comparators that convert, projections, value
// types the backends don't put into packs, ranges that aren't contiguous and
// volatile elements
static_assert(!min_max_kernel<seq_policy, int, decltype(pack_less)>);
static_assert(!min_max_kernel<seq_policy, int, std::less<long long>>);
static_assert(!min_max_kernel<seq_policy, int, std::less_equal<>>);
static_assert(!min_max_kernel<seq_policy, int, std::less<>, int (*)(int)>);
static_assert(!min_max_kernel<seq_policy, bool>);
static_assert(!min_max_kernel<seq_policy, long double>);
static_assert(!min_max_kernel<seq_policy, int, std::less<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(!min_max_kernel<seq_policy, int, std::less<>, hpx::identity,
    int volatile*>);

// a projection that accepts packs only when it isn't const, and a comparator
// that can be called only when it isn't const: the kernel calls both through
// const references, so the vectorpack policies take the scalar loop
struct mutable_pack_projection
{
    template <typename T>
        requires(std::is_arithmetic_v<T>)
    T operator()(T const& x) const
    {
        return x;
    }

    template <typename T>
        requires(!std::is_arithmetic_v<T>)
    T operator()(T const& x)
    {
        return x;
    }
};

struct mutable_less
{
    template <typename A, typename B>
    auto operator()(A const& a, B const& b)
    {
        return a < b;
    }
};

static_assert(!min_max_kernel<simd_policy, int, decltype(pack_less),
    mutable_pack_projection>);
static_assert(!min_max_kernel<par_simd_policy, int, mutable_less>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
using native_pack = hpx::parallel::traits::vector_pack_type_t<T, 0>;

template <typename T>
constexpr std::size_t lanes_of =
    hpx::parallel::traits::vector_pack_size_v<native_pack<T>>;

template <typename T>
constexpr std::size_t block_of = 64 * lanes_of<T>;

// a few distinct values in a pseudo-random order, so that the smallest and
// the largest values occur many times
template <typename T>
std::vector<T> few_values(std::size_t const count, std::uint32_t seed)
{
    std::vector<T> v(count);
    for (std::size_t i = 0; i != count; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        v[i] = static_cast<T>((seed >> 16) % 7 + 10);
    }
    return v;
}

// the kernels and the positions std finds
template <typename T, typename F>
std::size_t min_position(std::vector<T> const& v, F f)
{
    return static_cast<std::size_t>(
        detail::datapar_min_max_element<
            hpx::parallel::traits::datapar_packs<>>::smallest(v.data(),
            v.size(), f, hpx::identity{}) -
        v.data());
}

template <typename T, typename F>
std::size_t max_position(std::vector<T> const& v, F f)
{
    return static_cast<std::size_t>(
        detail::datapar_min_max_element<
            hpx::parallel::traits::datapar_packs<>>::largest(v.data(), v.size(),
            f, hpx::identity{}) -
        v.data());
}

template <typename T, typename F>
std::optional<std::pair<std::size_t, std::size_t>> min_max_positions(
    std::vector<T> const& v, F f)
{
    auto const result = detail::datapar_min_max_element<
        hpx::parallel::traits::datapar_packs<>>::smallest_and_largest(v.data(),
        v.size(), f, hpx::identity{});
    if (!result)
    {
        return std::nullopt;
    }
    return std::pair(static_cast<std::size_t>(result->min - v.data()),
        static_cast<std::size_t>(result->max - v.data()));
}

// the positions the scalar loops find: the first element that no later
// one comes before, the first element that no later one comes after (with
// NaN, < is no strict weak order, so std::min_element and
// std::max_element are no reference there)
template <typename T, typename F>
std::size_t expected_min(std::vector<T> const& v, F f)
{
    std::size_t smallest = 0;
    for (std::size_t i = 1; i < v.size(); ++i)
    {
        if (f(v[i], v[smallest]))
        {
            smallest = i;
        }
    }
    return smallest;
}

template <typename T, typename F>
std::size_t expected_max(std::vector<T> const& v, F f)
{
    std::size_t largest = 0;
    for (std::size_t i = 1; i < v.size(); ++i)
    {
        if (f(v[largest], v[i]))
        {
            largest = i;
        }
    }
    return largest;
}

template <typename T, typename F>
std::pair<std::size_t, std::size_t> expected_min_max(
    std::vector<T> const& v, F f)
{
    auto const result = std::minmax_element(v.begin(), v.end(), f);
    return std::pair(static_cast<std::size_t>(result.first - v.begin()),
        static_cast<std::size_t>(result.second - v.begin()));
}

template <typename T, typename F>
void test_kernels_against_std(std::vector<T> const& v, F f)
{
    HPX_TEST_EQ(min_position(v, f), expected_min(v, f));
    HPX_TEST_EQ(max_position(v, f), expected_max(v, f));
    auto const min_max = min_max_positions(v, f);
    HPX_TEST(min_max.has_value() && *min_max == expected_min_max(v, f));
}

// the kernels against std: lengths around the block boundaries, the
// smallest and the largest value at every block and in the tail, several
// times
template <typename T>
void test_kernels()
{
    constexpr std::size_t block = block_of<T>;
    detail::less const less;
    detail::greater const greater;

    for (std::size_t count :
        {std::size_t(0), std::size_t(1), std::size_t(2), lanes_of<T> + 1, block,
            block + 1, block + 2, 2 * block + 1, 3 * block + lanes_of<T> + 3})
    {
        auto const values = [count] {
            return few_values<T>(count, static_cast<std::uint32_t>(count + 1));
        };
        std::vector<T> v = values();
        test_kernels_against_std(v, less);
        test_kernels_against_std(v, greater);

        // a smaller and a larger value at one position, then at two
        for (std::size_t at :
            {std::size_t(0), std::size_t(1), count / 2, count - 1})
        {
            if (at >= count)
                continue;

            v[at] = T(1);
            HPX_TEST_EQ(min_position(v, less), at);
            HPX_TEST_EQ(max_position(v, greater), at);
            test_kernels_against_std(v, less);
            if (at + 1 < count)
            {
                v[count - 1] = T(1);
                HPX_TEST_EQ(min_position(v, less), at);
                test_kernels_against_std(v, less);
                test_kernels_against_std(v, greater);
            }
            v = values();

            v[at] = T(100);
            HPX_TEST_EQ(max_position(v, less), at);
            HPX_TEST_EQ(min_position(v, greater), at);
            test_kernels_against_std(v, less);
            if (at + 1 < count)
            {
                // the first one for max_element, the last for minmax_element
                v[count - 1] = T(100);
                HPX_TEST_EQ(max_position(v, less), at);
                auto const min_max = min_max_positions(v, less);
                HPX_TEST(min_max.has_value() && min_max->second == count - 1);
                test_kernels_against_std(v, less);
                test_kernels_against_std(v, greater);
            }
            v = values();
        }
    }

    // floating point: -0.0 and +0.0 compare equal (the first one is the
    // smallest or largest element, the last one the largest element of
    // minmax_element), a NaN is never taken unless it comes first, then it
    // is kept; minmax_element leaves ranges with NaN to the scalar loop
    if constexpr (std::is_floating_point_v<T>)
    {
        std::size_t const count = 2 * block + 5;
        T const nan = std::numeric_limits<T>::quiet_NaN();

        std::vector<T> v = few_values<T>(count, 3);
        v[block + 7] = T(0.0);
        v[block + 9] = T(-0.0);
        HPX_TEST_EQ(min_position(v, less), block + 7);
        test_kernels_against_std(v, less);

        for (T& x : v)
        {
            x = -x;
        }
        HPX_TEST_EQ(max_position(v, less), block + 7);
        auto const min_max = min_max_positions(v, less);
        HPX_TEST(min_max.has_value() && min_max->second == block + 9);
        test_kernels_against_std(v, less);

        for (std::size_t at : {std::size_t(3), block + 1, 2 * block + 3})
        {
            v[at] = nan;
            HPX_TEST_EQ(min_position(v, less), expected_min(v, less));
            HPX_TEST_EQ(max_position(v, less), expected_max(v, less));
            HPX_TEST_EQ(max_position(v, less), block + 7);
            HPX_TEST(!min_max_positions(v, less).has_value());
            v[at] = T(-11);
        }

        v[0] = nan;
        HPX_TEST_EQ(min_position(v, less), std::size_t(0));
        HPX_TEST_EQ(max_position(v, less), std::size_t(0));
        HPX_TEST_EQ(min_position(v, less), expected_min(v, less));
        HPX_TEST_EQ(max_position(v, less), expected_max(v, less));
        HPX_TEST(!min_max_positions(v, less).has_value());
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

// the scalar loop of minmax_element, as the reference where std may differ
// (NaN)
template <typename T>
auto scalar_minmax_element(std::vector<T> const& v)
{
    return detail::sequential_minmax_element_t<seq_policy>::invoke_default(
        hpx::execution::seq, v.begin(), v.end(), std::less<T>(),
        hpx::identity{});
}

template <typename Result, typename Iter>
bool same_min_max(Result const& result, std::pair<Iter, Iter> const& expected)
{
    return result.min == expected.first && result.max == expected.second;
}

template <typename Result, typename Expected>
bool same_min_max(Result const& result, Expected const& expected)
{
    return result.min == expected.min && result.max == expected.max;
}

// the algorithms against std
template <typename ExPolicy, typename T>
void test_algorithms(ExPolicy&& policy, std::size_t const size)
{
    std::vector<T> v = few_values<T>(size, 11);
    if (size > 2)
    {
        v[size / 3] = T(1);
        v[size - 1] = T(1);
        v[size / 4] = T(100);
        v[size / 2] = T(100);
    }

    auto const smallest = std::min_element(v.begin(), v.end());
    auto const largest = std::max_element(v.begin(), v.end());
    auto const both = std::minmax_element(v.begin(), v.end());

    HPX_TEST(hpx::min_element(policy, v.begin(), v.end()) == smallest);
    HPX_TEST(hpx::max_element(policy, v.begin(), v.end()) == largest);
    HPX_TEST(
        same_min_max(hpx::minmax_element(policy, v.begin(), v.end()), both));
    HPX_TEST(hpx::ranges::min_element(policy, v) == smallest);
    HPX_TEST(hpx::ranges::max_element(policy, v) == largest);
    HPX_TEST(same_min_max(hpx::ranges::minmax_element(policy, v), both));

    // the comparators the kernel takes the place of
    HPX_TEST(hpx::min_element(policy, v.begin(), v.end(), std::less<T>()) ==
        smallest);
    HPX_TEST(hpx::max_element(policy, v.begin(), v.end(), std::less<T>()) ==
        largest);
    HPX_TEST(same_min_max(
        hpx::minmax_element(policy, v.begin(), v.end(), std::less<T>()), both));
    HPX_TEST(
        hpx::ranges::min_element(policy, v, std::ranges::less()) == smallest);
    HPX_TEST(
        hpx::ranges::max_element(policy, v, std::ranges::less()) == largest);
    HPX_TEST(same_min_max(
        hpx::ranges::minmax_element(policy, v, std::ranges::less()), both));
    HPX_TEST(hpx::min_element(policy, v.begin(), v.end(), std::greater<>()) ==
        std::min_element(v.begin(), v.end(), std::greater<>()));
    HPX_TEST(hpx::max_element(policy, v.begin(), v.end(), std::greater<>()) ==
        std::max_element(v.begin(), v.end(), std::greater<>()));
    HPX_TEST(same_min_max(
        hpx::minmax_element(policy, v.begin(), v.end(), std::greater<>()),
        std::minmax_element(v.begin(), v.end(), std::greater<>())));

    // comparators and projections the vectorpack policies call with packs
    HPX_TEST(
        hpx::min_element(policy, v.begin(), v.end(), pack_less) == smallest);
    HPX_TEST(
        hpx::max_element(policy, v.begin(), v.end(), pack_less) == largest);
    HPX_TEST(same_min_max(
        hpx::minmax_element(policy, v.begin(), v.end(), pack_less), both));
    if constexpr (std::is_signed_v<T>)
    {
        auto const negate = [](auto const& x) { return -x; };
        auto const negated_less = [](T a, T b) { return -a < -b; };
        HPX_TEST(hpx::ranges::min_element(policy, v, pack_less, negate) ==
            std::min_element(v.begin(), v.end(), negated_less));
        HPX_TEST(hpx::ranges::max_element(policy, v, pack_less, negate) ==
            std::max_element(v.begin(), v.end(), negated_less));
        HPX_TEST(same_min_max(
            hpx::ranges::minmax_element(policy, v, pack_less, negate),
            std::minmax_element(v.begin(), v.end(), negated_less)));
    }

    // floating point: NaN and signed zeros as the scalar loops see them
    if constexpr (std::is_floating_point_v<T>)
    {
        if (size > 2)
        {
            T const nan = std::numeric_limits<T>::quiet_NaN();
            v[size / 2] = nan;
            v[size / 3] = T(-0.0);
            v[size - 1] = T(0.0);
            HPX_TEST(hpx::min_element(policy, v.begin(), v.end()) ==
                v.begin() +
                    static_cast<std::ptrdiff_t>(
                        expected_min(v, std::less<T>())));
            HPX_TEST(hpx::max_element(policy, v.begin(), v.end()) ==
                v.begin() +
                    static_cast<std::ptrdiff_t>(
                        expected_max(v, std::less<T>())));
            // the parallel forms pair the elements by part, so with NaN
            // their result can differ from the one of the scalar loop
            if constexpr (!hpx::is_parallel_execution_policy_v<
                              std::decay_t<ExPolicy>>)
            {
                HPX_TEST(same_min_max(
                    hpx::minmax_element(policy, v.begin(), v.end()),
                    scalar_minmax_element(v)));
            }
        }
    }
}

// a projection that makes a NaN of some elements: minmax_element leaves the
// range to the scalar loop (the parallel forms pair the elements by part, with
// NaN their result can differ from the one of the scalar loop)
template <typename ExPolicy>
void test_projected_nan(ExPolicy&& policy, std::size_t const size)
{
    std::vector<double> v = few_values<double>(size, 13);
    if (size > 3)
    {
        v[size / 3] = 100.0;
        v[size / 2] = 0.0;
    }

    // 0 / 0 for 0, x otherwise
    auto const proj = [](auto const& x) { return x * x / x; };
    auto const expected = hpx::ranges::minmax_element(hpx::execution::seq, v,
        std::less<>(), [](double x) { return x * x / x; });
    auto const result = hpx::ranges::minmax_element(policy, v, pack_less, proj);
    HPX_TEST(result.min == expected.min);
    HPX_TEST(result.max == expected.max);
}

// the reference of std::vector<bool> is a proxy, the scalar loops keep copies
// of the values
void test_bool_proxy()
{
    std::vector<bool> v = {true, false, true, false};
    HPX_TEST(hpx::min_element(hpx::execution::seq, v.begin(), v.end()) ==
        v.begin() + 1);
    HPX_TEST(
        hpx::max_element(hpx::execution::seq, v.begin(), v.end()) == v.begin());
    auto const result =
        hpx::minmax_element(hpx::execution::seq, v.begin(), v.end());
    HPX_TEST(result.min == v.begin() + 1);
    HPX_TEST(result.max == v.begin() + 2);
    HPX_TEST((v == std::vector<bool>{true, false, true, false}));
}

template <typename ExPolicy>
void test_sentinel(ExPolicy&& policy, std::size_t const size)
{
    std::vector<int> v = few_values<int>(size, 5);
    if (size > 1)
    {
        v[size - 1] = 1;
        v[0] = 100;
    }
    int const* first = v.data();
    int_sentinel const last{v.data() + size};
    auto const offset = [&](auto it) { return first + (it - v.begin()); };

    HPX_TEST(hpx::ranges::min_element(policy, first, last) ==
        offset(std::min_element(v.begin(), v.end())));
    HPX_TEST(hpx::ranges::max_element(policy, first, last) ==
        offset(std::max_element(v.begin(), v.end())));
    auto const both = std::minmax_element(v.begin(), v.end());
    auto const result = hpx::ranges::minmax_element(policy, first, last);
    HPX_TEST(result.min == offset(both.first));
    HPX_TEST(result.max == offset(both.second));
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
        par.with(hpx::execution::experimental::static_chunk_size(
                     block_of<T> + lanes + 3),
            hpx::execution::experimental::num_cores(4));
    test_algorithms<decltype(chunked) const&, T>(chunked, size);

    // the vectorpack policies take the kernel under every backend
    test_algorithms<simd_policy const&, T>(simd, size);
    test_algorithms<par_simd_policy const&, T>(par_simd, size);

    // packs of a given number of lanes; one lane is the scalar loop
    test_algorithms<fixed_size_simd_policy<2> const&, T>(
        fixed_size_simd<2>, size);
    test_algorithms<par_fixed_size_simd_policy<2> const&, T>(
        par_fixed_size_simd<2>, size);
    test_algorithms<fixed_size_simd_policy<1> const&, T>(
        fixed_size_simd<1>, size);
}

///////////////////////////////////////////////////////////////////////////////
// comparators and projections whose call operator isn't const, as the scalar
// loops take them
struct non_const_less
{
    bool operator()(int lhs, int rhs)
    {
        return lhs < rhs;
    }
};

struct non_const_negate
{
    int operator()(int value)
    {
        return -value;
    }
};

void test_non_const_callables()
{
    std::vector<int> const v = {2, 1, 3};

    HPX_TEST(hpx::min_element(v.begin(), v.end(), non_const_less()) ==
        v.begin() + 1);
    HPX_TEST(hpx::max_element(v.begin(), v.end(), non_const_less()) ==
        v.begin() + 2);
    auto const result =
        hpx::minmax_element(v.begin(), v.end(), non_const_less());
    HPX_TEST(result.min == v.begin() + 1 && result.max == v.begin() + 2);

    HPX_TEST(hpx::ranges::min_element(v, std::less<>(), non_const_negate()) ==
        v.begin() + 2);
    HPX_TEST(hpx::ranges::max_element(v, std::less<>(), non_const_negate()) ==
        v.begin() + 1);
    auto const projected =
        hpx::ranges::minmax_element(v, std::less<>(), non_const_negate());
    HPX_TEST(projected.min == v.begin() + 2 && projected.max == v.begin() + 1);
}

int hpx_main()
{
    test_non_const_callables();

    test_kernels<int>();
    test_kernels<std::uint8_t>();
    test_kernels<double>();
    test_kernels<float>();

    for (std::size_t size : {std::size_t(0), std::size_t(1), std::size_t(37),
             std::size_t(1000), std::size_t(100003)})
    {
        test_algorithms_all<int>(size);
        test_algorithms_all<double>(size);
        test_algorithms_all<std::uint8_t>(size);

        using namespace hpx::execution;
        test_sentinel(seq, size);
        test_sentinel(par, size);
        test_sentinel(simd, size);
        test_sentinel(par_simd, size);

        test_projected_nan(seq, size);
        test_projected_nan(simd, size);
    }
    test_bool_proxy();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
