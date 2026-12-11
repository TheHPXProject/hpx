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
// policies call the user's function objects with packs.)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <type_traits>
#include <vector>

struct int_identity
{
    int const& operator()(int const& v) const noexcept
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
}

int hpx_main()
{
    test_identity_projection(hpx::execution::seq);
    test_identity_projection(hpx::execution::par);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
