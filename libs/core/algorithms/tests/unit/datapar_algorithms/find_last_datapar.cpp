//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// find_last, find_last_if and find_last_if_not search packs of elements from
// the end where the result can't differ from the element-wise search. Check
// which calls do, and all results against those of a plain loop.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <forward_list>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using simd_policy = hpx::execution::simd_policy;

template <typename T>
using iterator_of = typename std::vector<T>::iterator;

template <typename ExPolicy, typename T, typename U,
    typename Proj = hpx::identity, typename Iter = iterator_of<T>>
constexpr bool find_last_kernel =
    detail::datapar_find_last_applies<ExPolicy, Iter, U, Proj>();

template <typename ExPolicy, typename T, typename Pred,
    typename Proj = hpx::identity, typename Iter = iterator_of<T>>
constexpr bool find_last_if_kernel =
    detail::datapar_find_last_if_applies<ExPolicy, Iter, Pred, Proj>();

template <typename T>
using equal_to_value =
    decltype(hpx::bind_back(std::equal_to<>(), std::declval<T>()));

// a predicate and a projection for elements and packs, not marked as giving
// the same results for packs
template <typename T>
struct is_value
{
    T value;

    template <typename V>
    auto operator()(V const& v) const
    {
        return v == V(value);
    }
};

struct twice
{
    template <typename V>
    auto operator()(V const& v) const
    {
        return V(v + v);
    }
};

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(find_last_kernel<seq_policy, int, int>);
static_assert(find_last_kernel<par_policy, float, float>);
static_assert(find_last_kernel<simd_policy, int, int>);
static_assert(find_last_if_kernel<seq_policy, int, equal_to_value<int>>);
static_assert(find_last_if_kernel<simd_policy, int, equal_to_value<int>>);
// the vectorpack policies take all predicates and projections for packs
static_assert(find_last_if_kernel<simd_policy, int, is_value<int>, twice>);
#endif

// values compared in a wider type, projections, predicates not known to give
// the same results for packs or not callable with them, ranges that aren't
// contiguous and volatile elements
static_assert(!find_last_kernel<seq_policy, std::uint8_t, int>);
static_assert(!find_last_kernel<simd_policy, std::uint8_t, int>);
static_assert(!find_last_kernel<seq_policy, int, int, twice>);
static_assert(!find_last_kernel<seq_policy, int, int, hpx::identity,
    std::deque<int>::iterator>);
static_assert(
    !find_last_kernel<simd_policy, int, int, hpx::identity, int volatile*>);
static_assert(!find_last_if_kernel<seq_policy, int, is_value<int>>);
static_assert(!find_last_if_kernel<simd_policy, int, bool (*)(int)>);

///////////////////////////////////////////////////////////////////////////////
template <typename Iter, typename F>
Iter expected_last(Iter first, Iter last, F&& f)
{
    Iter result = last;
    for (/**/; first != last; ++first)
    {
        if (f(*first))
            result = first;
    }
    return result;
}

template <typename ExPolicy, typename Iter, typename T>
void test_range(ExPolicy const& policy, Iter first, Iter last, T const two)
{
    auto const is_two = [two](T const& v) { return v == two; };
    Iter const expected = expected_last(first, last, is_two);

    HPX_TEST(hpx::find_last(policy, first, last, two) == expected);

    // a comparison bound to a value, a predicate for packs and one that takes
    // elements only
    auto const equal = hpx::bind_back(std::equal_to<>(), two);
    auto const not_equal = hpx::bind_back(std::not_equal_to<>(), two);
    HPX_TEST(hpx::find_last_if(policy, first, last, equal) == expected);
    HPX_TEST(
        hpx::find_last_if(policy, first, last, is_value<T>{two}) == expected);
    HPX_TEST(hpx::find_last_if(policy, first, last, is_two) == expected);
    HPX_TEST(hpx::find_last_if_not(policy, first, last, not_equal) == expected);

    Iter const expected_not =
        expected_last(first, last, [&](T const& v) { return !is_two(v); });
    HPX_TEST(hpx::find_last_if_not(policy, first, last, is_value<T>{two}) ==
        expected_not);
    HPX_TEST(
        hpx::find_last_if_not(policy, first, last, is_two) == expected_not);
}

template <typename T, typename ExPolicy>
void test_sizes(ExPolicy const& policy)
{
    std::vector<std::size_t> sizes(140);
    std::iota(sizes.begin(), sizes.end(), std::size_t(0));
    sizes.insert(sizes.end(), {1000, 4097, 100003});

    for (std::size_t const size : sizes)
    {
        // no match, all matches, one match, and two of which the last counts
        std::vector<T> c(size, T(1));
        test_range(policy, c.begin(), c.end(), T(2));
        test_range(policy, c.begin(), c.end(), T(1));

        for (std::size_t const pos :
            {std::size_t(0), std::size_t(1), std::size_t(8), std::size_t(31),
                std::size_t(64), size / 2, size - 2, size - 1})
        {
            if (pos >= size)
                continue;

            std::fill(c.begin(), c.end(), T(1));
            c[pos] = T(2);
            test_range(policy, c.begin(), c.end(), T(2));
            c[pos / 2] = T(2);
            test_range(policy, c.cbegin(), c.cend(), T(2));
        }
    }
}

// what the element-wise search handles
template <typename ExPolicy>
void test_fallbacks(ExPolicy const& policy)
{
    std::vector<int> v(1000, 1);
    v[300] = v[700] = 2;

    std::deque<int> d(v.begin(), v.end());
    test_range(policy, d.begin(), d.end(), 2);

    std::forward_list<int> l(v.begin(), v.end());
    test_range(policy, l.begin(), l.end(), 2);

    // 258 is no std::uint8_t, though it is 2 converted to one
    std::vector<std::uint8_t> b(v.begin(), v.end());
    HPX_TEST(hpx::find_last(policy, b.begin(), b.end(), 258) == b.end());
    HPX_TEST(hpx::find_last(policy, b.begin(), b.end(), 2) == b.begin() + 700);

    // NaN isn't equal to anything
    float const nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> f(1000, nan);
    HPX_TEST(hpx::find_last(policy, f.begin(), f.end(), nan) == f.end());
}

template <typename ExPolicy>
void test_policy(ExPolicy const& policy)
{
    test_sizes<std::int8_t>(policy);
    test_sizes<std::int16_t>(policy);
    test_sizes<int>(policy);
    test_sizes<std::int64_t>(policy);
    test_sizes<float>(policy);
    test_sizes<double>(policy);
    test_fallbacks(policy);
}

int hpx_main()
{
    using namespace hpx::execution;
    test_policy(seq);
    test_policy(par);
    test_policy(simd);
    test_policy(par_simd);
    test_policy(par.with(hpx::execution::experimental::static_chunk_size(17)));
    test_policy(
        par_simd.with(hpx::execution::experimental::static_chunk_size(17)));
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};
    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
