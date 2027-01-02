//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <algorithm>
#include <deque>
#include <limits>
#include <span>
#include <string>
#include <vector>

template <typename Policy, typename Range1, typename Range2,
    typename Comp = std::less<>, typename Proj = std::identity>
void compare(Policy policy, Range1 const& left, Range2 const& right,
    Comp comp = {}, Proj proj = {})
{
    using value_type = typename Range1::value_type;
    auto const size = left.size();
    std::vector<value_type> actual(size + 2, 99);
    auto expected = actual;
    auto const ref = std::ranges::set_difference(
        left, right, expected.begin() + 1, comp, proj, proj);

    auto const result = hpx::ranges::set_difference(
        policy, left, right, actual.begin() + 1, comp, proj, proj);
    HPX_TEST(result.in == left.end());
    HPX_TEST_EQ(result.out - actual.begin(), ref.out - expected.begin());
    HPX_TEST(actual == expected);
}

template <typename Policy>
void test(Policy policy)
{
    std::vector<std::string> const words1{"ant", "bee", "bee", "cat"};
    std::vector<std::string> const words2{"bee", "cat"};
    std::vector<std::string> matched(4, "guard");
    auto const result =
        hpx::ranges::set_difference(policy, words1, words2, matched.begin());
    HPX_TEST(result.in == words1.end());
    HPX_TEST(result.out == matched.begin() + 2);
    HPX_TEST(
        matched == (std::vector<std::string>{"ant", "bee", "guard", "guard"}));

    using values = std::vector<int>;
    compare(policy, values{}, values{1});
    compare(policy, values{1}, values{});
    compare(policy, values{1, 2, 3}, values{2, 4});
    compare(policy, values{6, 4, 2, 1}, values{7, 6, 2}, std::greater<>{});
    compare(
        policy, values{1, 2, 3, 5}, values{2, 4, 8},
        [](int a, int b) { return a < b; }, [](int x) { return x / 2; });
    compare(policy, std::deque<int>{1, 2, 5, 8}, values{2, 4, 8});
    compare(policy, values{1, 2}, std::vector<long>{2, 3});

    values left(4097), right(4097);
    for (int i = 0; i != 4097; ++i)
    {
        left[i] = 2 * i;
        right[i] = 2 * i + 1;
    }
    compare(policy, left, right);
    compare(policy, left, values{7, 16, 160, 4096, 8192});
    compare(policy, values{7, 16, 160, 4096, 8192}, left);

    left.assign(4097, 4);
    right.assign(3073, 4);
    left.front() = (std::numeric_limits<int>::min)();
    right.front() = (std::numeric_limits<int>::min)();
    left.back() = (std::numeric_limits<int>::max)();
    right.back() = (std::numeric_limits<int>::max)();
    compare(policy, left, right);

    std::span<int const> unaligned(left.data() + 1, left.size() - 1);
    compare(policy, unaligned, right);
    compare(policy, std::vector<unsigned>{0, 0, 1, ~0u},
        std::vector<unsigned>{0, 1, ~0u});
    compare(policy, std::vector<signed char>{-128, -2, 1, 127},
        std::vector<signed char>{-128, 4, 127});
    compare(policy, std::vector<short>{-3, -2, 1, 77},
        std::vector<short>{2, 4, 77});
    compare(policy, std::vector<long long>{-3, -2, 1, 77},
        std::vector<long long>{2, 4, 77});

    std::vector<long> converted(left.size() + 1, -1);
    auto const end = hpx::set_difference(policy, left.begin(), left.end(),
        right.begin(), right.end(), converted.begin());
    std::vector<long> expected(left.size() + 1, -1);
    auto const expected_end = std::set_difference(
        left.begin(), left.end(), right.begin(), right.end(), expected.begin());
    HPX_TEST_EQ(end - converted.begin(), expected_end - expected.begin());
    HPX_TEST(converted == expected);
}

int hpx_main()
{
    test(hpx::execution::simd);
    test(hpx::execution::par_simd);
    return hpx::finalize();
}

int main(int argc, char** argv)
{
    hpx::init_params params;
    params.cfg = {"hpx.os_threads=4"};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
    return hpx::util::report_errors();
}
#else
int main() {}
#endif
