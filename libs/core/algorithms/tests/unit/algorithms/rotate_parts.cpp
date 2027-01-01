//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::rotate at many split points, so that all ways to rotate a range run:
// moving parts as long as the shorter one, through a buffer if that one is
// short, swapping equal parts, and the reversals (policies that give a future)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <iterator>
#include <numeric>
#include <string>
#include <type_traits>
#include <vector>

// the split points of a range of n elements: near both ends, at ratios of
// the parts with and without a rest, and in the middle
std::vector<std::size_t> split_points(std::size_t const n)
{
    std::vector<std::size_t> points = {0, 1, 2, 3, 7, 100, 1000, n / 64, n / 32,
        n / 8, n / 6, n / 5, n / 4, n / 3, n / 2, n - n / 3, n - n / 5,
        n - n / 32, n - 1000, n - 100, n - 7, n - 2, n - 1, n};
    std::erase_if(points, [n](std::size_t const p) { return p > n; });
    return points;
}

// elements too large for the buffers
struct large
{
    std::array<std::size_t, 40> values;

    bool operator==(large const&) const = default;
};

// trivially copyable, but can only be moved
struct movable
{
    std::size_t value;

    movable() = default;
    explicit movable(std::size_t const v)
      : value(v)
    {
    }
    movable(movable const&) = delete;
    movable(movable&&) = default;
    movable& operator=(movable const&) = delete;
    movable& operator=(movable&&) = default;
    ~movable() = default;
};
static_assert(std::is_trivially_copyable_v<movable> &&
    std::is_trivially_default_constructible_v<movable>);

template <typename ExPolicy>
void test_rotate_movable(ExPolicy policy)
{
    std::size_t const n = 100003;
    for (std::size_t const split : {std::size_t(1), n / 3, n / 2, n - 1})
    {
        std::vector<movable> c(n);
        std::generate(c.begin(), c.end(),
            [i = std::size_t(0)]() mutable { return movable(i++); });

        hpx::rotate(policy, c.begin(),
            std::next(c.begin(), static_cast<std::ptrdiff_t>(split)), c.end());

        HPX_TEST(std::all_of(
            c.begin(), c.end(), [i = split](movable const& m) mutable {
                return m.value == i++ % n;
            }));
    }
}

// rotates the elements between two guard elements of a range of values and
// compares the result with std::rotate's
template <typename T, typename Container = std::vector<T>, typename ExPolicy,
    typename MakeValue>
void test_rotate_parts(ExPolicy policy, MakeValue make_value)
{
    for (std::size_t const n : {std::size_t(0), std::size_t(1), std::size_t(10),
             std::size_t(1007), std::size_t(100003)})
    {
        std::vector<std::size_t> indices(n + 2);
        std::iota(indices.begin(), indices.end(), std::size_t(0));
        std::vector<T> values;
        values.reserve(indices.size());
        std::ranges::transform(indices, std::back_inserter(values), make_value);

        for (std::size_t const split : split_points(n))
        {
            Container c(values.begin(), values.end());
            Container expected = c;
            auto const first = std::next(c.begin());
            auto const new_first =
                std::next(first, static_cast<std::ptrdiff_t>(split));
            auto const last = std::prev(c.end());

            auto const result = [&] {
                if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
                {
                    return hpx::rotate(policy, first, new_first, last).get();
                }
                else
                {
                    return hpx::rotate(policy, first, new_first, last);
                }
            }();

            std::rotate(std::next(expected.begin()),
                std::next(
                    expected.begin(), static_cast<std::ptrdiff_t>(split + 1)),
                std::prev(expected.end()));
            HPX_TEST(result ==
                std::next(first, static_cast<std::ptrdiff_t>(n - split)));
            HPX_TEST(c == expected);
        }
    }
}

template <typename ExPolicy>
void test_rotate_parts(ExPolicy policy)
{
    // trivially copyable
    test_rotate_parts<std::size_t>(
        policy, [](std::size_t const i) { return i; });
    test_rotate_parts<double>(
        policy, [](std::size_t const i) { return static_cast<double>(i); });
    test_rotate_parts<large>(
        policy, [](std::size_t const i) { return large{{{i, i + 1}}}; });
    // iterators that aren't contiguous
    test_rotate_parts<std::size_t, std::deque<std::size_t>>(
        policy, [](std::size_t const i) { return i; });
    // not trivially copyable
    test_rotate_parts<std::string>(
        policy, [](std::size_t const i) { return std::to_string(i); });
}

int hpx_main()
{
    using namespace hpx::execution;

    test_rotate_movable(seq);
    test_rotate_movable(par);

    test_rotate_parts(seq);
    test_rotate_parts(par);
    test_rotate_parts(par_unseq);
    test_rotate_parts(par(task));
    test_rotate_parts(par.on(
        hpx::execution::experimental::shared_suspending_fork_join_executor()));
    test_rotate_parts(par.on(hpx::execution::parallel_executor()));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
