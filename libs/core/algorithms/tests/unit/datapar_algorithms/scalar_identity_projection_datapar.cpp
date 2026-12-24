//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A projection declared an identity (hpx::traits::is_identity_projection)
// that takes only single elements: the algorithms that take their datapar
// kernels for the policies other than the vectorpack ones because the
// projection is an identity must not call it with packs. A call with
// anything but an int selects the deleted overload, so this test doesn't
// compile if a kernel passes a pack to the projection. (The vectorpack
// policies call the user's function objects with packs, except in the
// algorithms test_vectorpack_identity_projection runs.)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <type_traits>
#include <vector>

struct int_identity
{
    int operator()(int v) const noexcept
    {
        return v;
    }

    template <typename U>
        requires(!std::is_same_v<std::remove_cvref_t<U>, int>)
    void operator()(U&&) const = delete;
};

template <>
struct hpx::traits::is_identity_projection<int_identity> : std::true_type
{
};

static_assert(hpx::traits::is_identity_projection_v<int_identity>);

// A projection declared an identity that returns a copy of its argument,
// for packs as well, and a predicate that accepts only rvalues: the scalar
// loops call it with the copies, the datapar kernels would call it with the
// values hpx::identity returns (which they call in place of the
// projection). The vectorpack policies must check the predicate with those
// and take the scalar loop.
struct copy_identity
{
    template <typename T>
    T operator()(T const& v) const
    {
        return v;
    }
};

template <>
struct hpx::traits::is_identity_projection<copy_identity> : std::true_type
{
};

template <typename Op>
struct rvalue_predicate
{
    template <typename T, typename U>
        requires(!std::is_reference_v<T> && !std::is_reference_v<U>)
    auto operator()(T&& a, U&& b) const
    {
        return Op()(a, b);
    }
};

template <typename ExPolicy>
void test_identity_projection(ExPolicy const& policy)
{
    int_identity const proj;
    std::size_t const n = 1007;

    std::vector<int> a(n);
    std::iota(a.begin(), a.end(), 0);
    std::vector<int> b = a;
    b[n / 2] = -1;

    // equal, mismatch
    HPX_TEST(hpx::ranges::equal(policy, a, a, std::equal_to<>(), proj, proj));
    HPX_TEST(!hpx::ranges::equal(policy, a, b, std::equal_to<>(), proj, proj));
    {
        auto const r =
            hpx::ranges::mismatch(policy, a, b, std::equal_to<>(), proj, proj);
        HPX_TEST_EQ(std::distance(a.begin(), r.in1),
            static_cast<std::ptrdiff_t>(n / 2));
    }

    // find, adjacent_find, count
    HPX_TEST(hpx::ranges::find(policy, a, 500, proj) == a.begin() + 500);
    {
        std::vector<int> c = a;
        c[700] = c[699];
        HPX_TEST(hpx::ranges::adjacent_find(
                     policy, c, std::equal_to<>(), proj) == c.begin() + 699);
    }
    HPX_TEST_EQ(
        hpx::ranges::count(policy, a, 3, proj), static_cast<std::ptrdiff_t>(1));

    // is_sorted, lexicographical_compare
    HPX_TEST(hpx::ranges::is_sorted(policy, a, std::less<>(), proj));
    HPX_TEST(!hpx::ranges::is_sorted(policy, b, std::less<>(), proj));
    HPX_TEST(hpx::ranges::lexicographical_compare(
        policy, b, a, std::less<>(), proj, proj));

    // min_element, max_element, minmax_element
    HPX_TEST(hpx::ranges::min_element(policy, b, std::less<>(), proj) ==
        b.begin() + n / 2);
    HPX_TEST(hpx::ranges::max_element(policy, a, std::less<>(), proj) ==
        a.end() - 1);
    {
        auto const r =
            hpx::ranges::minmax_element(policy, b, std::less<>(), proj);
        HPX_TEST(r.min == b.begin() + n / 2);
        HPX_TEST(r.max == b.end() - 1);
    }

    // replace
    {
        std::vector<int> c = a;
        hpx::ranges::replace(policy, c, 5, 42, proj);
        HPX_TEST_EQ(c[5], 42);
        HPX_TEST_EQ(std::count(c.begin(), c.end(), 42), 2);
    }

    // merge
    {
        std::vector<int> d(2 * n);
        hpx::ranges::merge(policy, a, a, d.begin(), std::less<>(), proj, proj);
        HPX_TEST(std::is_sorted(d.begin(), d.end()));
        HPX_TEST_EQ(d[2 * n - 1], static_cast<int>(n - 1));
    }

    // the transform scans, the conversion declared an identity
    {
        std::vector<int> e(n);
        std::vector<int> expected(n);
        std::inclusive_scan(a.begin(), a.end(), expected.begin());
        hpx::transform_inclusive_scan(
            policy, a.begin(), a.end(), e.begin(), std::plus<>(), proj);
        HPX_TEST(e == expected);

        std::exclusive_scan(a.begin(), a.end(), expected.begin(), 0);
        hpx::transform_exclusive_scan(
            policy, a.begin(), a.end(), e.begin(), 0, std::plus<>(), proj);
        HPX_TEST(e == expected);
    }
}

// The vectorpack policies call the predicates of these algorithms with packs
// if they accept them, called with the results of the projections the
// kernels call: hpx::identity for a projection declared an identity, which
// is never called with packs then.
template <typename ExPolicy>
void test_vectorpack_identity_projection(ExPolicy const& policy)
{
    int_identity const proj;
    std::size_t const n = 1007;

    std::vector<int> a(n);
    std::iota(a.begin(), a.end(), 0);
    std::vector<int> b = a;
    b[n / 2] = -1;

    // equal, mismatch
    HPX_TEST(hpx::ranges::equal(policy, a, a, std::equal_to<>(), proj, proj));
    HPX_TEST(!hpx::ranges::equal(policy, a, b, std::equal_to<>(), proj, proj));
    {
        auto const r =
            hpx::ranges::mismatch(policy, a, b, std::equal_to<>(), proj, proj);
        HPX_TEST_EQ(std::distance(a.begin(), r.in1),
            static_cast<std::ptrdiff_t>(n / 2));
    }

    // lexicographical_compare
    HPX_TEST(hpx::ranges::lexicographical_compare(
        policy, b, a, std::less<>(), proj, proj));

    // min_element, max_element, minmax_element
    HPX_TEST(hpx::ranges::min_element(policy, b, std::less<>(), proj) ==
        b.begin() + n / 2);
    HPX_TEST(hpx::ranges::max_element(policy, a, std::less<>(), proj) ==
        a.end() - 1);
    {
        auto const r =
            hpx::ranges::minmax_element(policy, b, std::less<>(), proj);
        HPX_TEST(r.min == b.begin() + n / 2);
        HPX_TEST(r.max == b.end() - 1);
    }

    // adjacent_find, with a predicate not known to compare with == (the
    // kernel calls it with packs, and hpx::identity in place of the
    // projection the algorithm wraps it with)
    {
        std::vector<int> c = a;
        c[700] = c[699];
        auto const equal = [](auto const& x, auto const& y) { return x == y; };
        HPX_TEST(hpx::ranges::adjacent_find(policy, c, equal, proj) ==
            c.begin() + 699);
    }

    // an rvalue-only predicate with a projection declared an identity that
    // returns copies takes the scalar loop (hpx::ranges::equal doesn't
    // accept such a predicate, its constraints call it with references)
    copy_identity const copy;
    rvalue_predicate<std::equal_to<>> const pred;
    {
        auto const r = hpx::ranges::mismatch(policy, a, b, pred, copy, copy);
        HPX_TEST_EQ(std::distance(a.begin(), r.in1),
            static_cast<std::ptrdiff_t>(n / 2));
    }
}

int hpx_main()
{
    test_identity_projection(hpx::execution::seq);
    test_identity_projection(hpx::execution::par);

    test_vectorpack_identity_projection(hpx::execution::simd);
    test_vectorpack_identity_projection(hpx::execution::par_simd);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
