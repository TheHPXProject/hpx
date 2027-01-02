//  Copyright (c) 2027 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <forward_list>
#include <functional>
#include <iterator>
#include <limits>
#include <vector>

template <typename Policy, typename Left, typename Right>
void test_ranges(Policy policy, Left const& left, Right const& right)
{
    bool const expected =
        std::includes(left.begin(), left.end(), right.begin(), right.end());
    HPX_TEST_EQ(hpx::includes(policy, left.begin(), left.end(), right.begin(),
                    right.end()),
        expected);
    HPX_TEST_EQ(hpx::ranges::includes(policy, left, right), expected);
}

template <typename Policy>
void test_adaptive(Policy policy)
{
    using values = std::vector<std::int32_t>;
    test_ranges(policy, values{}, values{});
    test_ranges(policy, values{}, values{1});
    test_ranges(policy, values{1}, values{});
    test_ranges(policy, values{1, 2, 2}, values{2, 2, 2});

    values left(8192);
    for (std::size_t i = 0; i != left.size(); ++i)
    {
        left[i] = static_cast<std::int32_t>(2 * (i / 37));
    }

    for (std::size_t ratio : {8, 15, 16, 17, 32, 64, 128})
    {
        values right;
        for (std::size_t i = 0; i < left.size(); i += ratio)
        {
            right.push_back(left[i]);
        }
        test_ranges(policy, left, right);
        right.front() = -1;
        test_ranges(policy, left, right);
        right.front() = 0;
        right.back() = left.back() + 1;
        test_ranges(policy, left, right);
    }

    // Long equal-key runs cross the fixed chunk boundaries. The longer
    // subset is smaller than the superset, but asks for too many copies.
    values const repeats(37, 20);
    test_ranges(policy, left, repeats);
    test_ranges(policy, left, values(38, 20));

    values scan_subset(37, 20);
    for (std::size_t i = 512; i < left.size(); i += 16)
    {
        if (left[i] != 20)
        {
            scan_subset.push_back(left[i]);
        }
    }
    std::sort(scan_subset.begin(), scan_subset.end());
    test_ranges(policy, left, scan_subset);
    scan_subset.insert(
        std::lower_bound(scan_subset.begin(), scan_subset.end(), 20), 20);
    test_ranges(policy, left, scan_subset);

    values const few{0, 20, 20, left.back()};
    test_ranges(
        policy, std::deque<std::int32_t>(left.begin(), left.end()), few);
    test_ranges(
        policy, std::forward_list<std::int32_t>(left.begin(), left.end()), few);

    using wide_values = std::vector<std::uint64_t>;
    auto const high = std::uint64_t{1} << 63;
    auto const max = (std::numeric_limits<std::uint64_t>::max)();
    wide_values wide(512, high);
    wide.front() = 0;
    wide.back() = max;
    test_ranges(policy, wide, wide_values{0, high, high, max});
    test_ranges(policy, wide, wide_values{high - 1});
    test_ranges(policy, wide, wide_values{max, max});

    auto const desc = std::greater<>{};
    std::reverse(left.begin(), left.end());
    values const needle{left.front(), 40, 0};
    HPX_TEST_EQ(hpx::includes(policy, left.begin(), left.end(), needle.begin(),
                    needle.end(), desc),
        std::includes(
            left.begin(), left.end(), needle.begin(), needle.end(), desc));

    std::reverse(left.begin(), left.end());
    auto const divide = [](std::int32_t x) { return x / 2; };
    HPX_TEST_EQ(
        hpx::ranges::includes(policy, left, few, std::less<>{}, divide, divide),
        std::ranges::includes(left, few, std::less<>{}, divide, divide));
}

template <typename T>
struct unsized_end
{
    T const* end;

    friend bool operator==(T const* iter, unsized_end sent)
    {
        return iter == sent.end;
    }
};

template <typename Policy>
void test_sentinels(Policy policy)
{
    std::array<int, 256> left{};
    std::array<int, 4> const right{{0, 0, 0, 0}};
    auto const last1 = left.data() + left.size();
    auto const last2 = right.data() + right.size();
    bool const expected =
        std::includes(left.data(), last1, right.data(), last2);
    HPX_TEST_EQ(hpx::ranges::includes(policy,
                    std::counted_iterator(left.data(), std::ptrdiff_t{256}),
                    std::default_sentinel,
                    std::counted_iterator(right.data(), std::ptrdiff_t{4}),
                    std::default_sentinel),
        expected);
    HPX_TEST_EQ(
        hpx::ranges::includes(policy, static_cast<int const*>(left.data()),
            unsized_end<int>{last1}, right.data(), unsized_end<int>{last2}),
        expected);
}

int hpx_main()
{
    namespace ex = hpx::execution;
    // Use deterministic chunk boundaries for the duplicate-run regression.
    auto const par = ex::par.with(ex::experimental::static_chunk_size(127));
    test_adaptive(ex::seq);
    test_adaptive(par);
    test_sentinels(ex::seq);
    test_sentinels(par);

    std::vector<int> const left(1024, 7);
    std::array<int, 3> const right{{7, 7, 7}};
    HPX_TEST(hpx::includes(
        ex::seq(ex::task), left.begin(), left.end(), right.begin(), right.end())
            .get());
    HPX_TEST(hpx::includes(
        par(ex::task), left.begin(), left.end(), right.begin(), right.end())
            .get());
    return hpx::finalize();
}

int main(int argc, char** argv)
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
