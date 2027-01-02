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
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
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
    auto const size = (std::min) (left.size(), right.size());
    std::vector<value_type> actual(size + 2, 99);
    auto expected = actual;
    auto const ref = std::ranges::set_intersection(
        left, right, expected.begin() + 1, comp, proj, proj);

    auto const result = hpx::ranges::set_intersection(
        policy, left, right, actual.begin() + 1, comp, proj, proj);
    HPX_TEST(result.in1 == left.end());
    HPX_TEST(result.in2 == right.end());
    HPX_TEST_EQ(result.out - actual.begin(), ref.out - expected.begin());
    HPX_TEST(actual == expected);
}

template <typename T, typename Policy>
void test_integral(Policy policy, T offset)
{
    using values = std::vector<T>;
    values left(4097), right(4097);
    for (std::size_t i = 0; i != 4097; ++i)
    {
        left[i] = offset + static_cast<T>(2 * i);
        right[i] = offset + static_cast<T>(2 * i + 1);
    }
    compare(policy, left, right);
    values const sparse{
        offset + 7, offset + 16, offset + 160, offset + 4096, offset + 8192};
    compare(policy, left, sparse);
    compare(policy, sparse, left);

    left.assign(4097, 4);
    right.assign(3073, 4);
    left.front() = (std::numeric_limits<T>::min)();
    right.front() = (std::numeric_limits<T>::min)();
    left.back() = (std::numeric_limits<T>::max)();
    right.back() = (std::numeric_limits<T>::max)();
    compare(policy, left, right);

    std::span<T const> unaligned(left.data() + 1, left.size() - 1);
    compare(policy, unaligned, right);
}

template <typename Policy>
void test(Policy policy)
{
    std::vector<std::string> const words1{"ant", "bee", "bee", "cat"};
    std::vector<std::string> const words2{"bee", "cat", "dog"};
    std::vector<std::string> matched(3, "guard");
    auto const result =
        hpx::ranges::set_intersection(policy, words1, words2, matched.begin());
    HPX_TEST(result.in1 == words1.end());
    HPX_TEST(result.in2 == words2.end());
    HPX_TEST(result.out == matched.begin() + 2);
    HPX_TEST(matched == (std::vector<std::string>{"bee", "cat", "guard"}));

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

    test_integral<std::int32_t>(policy, 0);
    test_integral<std::int64_t>(policy, 0);
    test_integral<std::uint32_t>(policy, std::uint32_t{1} << 31);
    test_integral<std::uint64_t>(policy, std::uint64_t{1} << 63);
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
