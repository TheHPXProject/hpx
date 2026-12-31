//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::shift_left and hpx::shift_right by many distances, so that all ways to
// shift a range run: moving parts as long as the distance, through a buffer if
// that one is short, and the reversals (policies that give a future)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <iterator>
#include <string>
#include <type_traits>
#include <vector>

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

    bool operator==(movable const&) const = default;
};
static_assert(std::is_trivially_copyable_v<movable> &&
    std::is_trivially_default_constructible_v<movable>);

template <typename ExPolicy, typename Result>
auto get_result(Result&& result)
{
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        return result.get();
    }
    else
    {
        return result;
    }
}

// shifts the elements between two guard elements of a range
template <typename Container, typename ExPolicy, typename MakeValue>
void test_shift_parts(ExPolicy policy, MakeValue make_value)
{
    for (std::size_t const size : {std::size_t(1), std::size_t(10),
             std::size_t(1007), std::size_t(100003)})
    {
        for (std::size_t const n : {std::size_t(0), std::size_t(1),
                 std::size_t(7), std::size_t(100), size / 32, size / 5,
                 size / 3, size / 2, size - size / 3, size - 1, size, size + 1})
        {
            for (bool const left : {true, false})
            {
                Container c(size + 2);
                std::generate(
                    c.begin(), c.end(), [&, i = std::size_t(0)]() mutable {
                        return make_value(i++);
                    });
                auto const first = std::next(c.begin());
                auto const last = std::prev(c.end());
                auto const at = [&](std::size_t const pos) {
                    return std::next(first, static_cast<std::ptrdiff_t>(pos));
                };

                auto const result = get_result<ExPolicy>(left ?
                        hpx::shift_left(policy, first, last, n) :
                        hpx::shift_right(policy, first, last, n));

                // nothing moves if n is zero or not less than the size
                bool const moves = n != 0 && n < size;
                std::size_t const kept =
                    moves ? size - n : (n == 0 ? size : std::size_t(0));
                HPX_TEST(result == (left ? at(kept) : at(size - kept)));

                std::size_t const offset = moves ? n : std::size_t(0);
                std::size_t const checked = size - offset;
                HPX_TEST(
                    std::equal(at(left ? 0 : offset), at(left ? checked : size),
                        hpx::util::counting_iterator<std::size_t>(
                            left ? offset + 1 : 1),
                        [&](auto const& value, std::size_t const i) {
                            return value == make_value(i);
                        }));
                HPX_TEST(c.front() == make_value(0));
                HPX_TEST(c.back() == make_value(size + 1));
            }
        }
    }
}

template <typename ExPolicy>
void test_shift_parts(ExPolicy policy)
{
    auto const index = [](std::size_t const i) { return i; };

    // trivially copyable
    test_shift_parts<std::vector<std::size_t>>(policy, index);
    test_shift_parts<std::vector<large>>(
        policy, [](std::size_t const i) { return large{{{i, i + 1}}}; });
    test_shift_parts<std::vector<movable>>(
        policy, [](std::size_t const i) { return movable(i); });
    // iterators that aren't contiguous
    test_shift_parts<std::deque<std::size_t>>(policy, index);
    // not trivially copyable
    test_shift_parts<std::vector<std::string>>(
        policy, [](std::size_t const i) { return std::to_string(i); });
}

int hpx_main()
{
    using namespace hpx::execution;

    test_shift_parts(seq);
    test_shift_parts(par);
    test_shift_parts(par_unseq);
    test_shift_parts(par(task));
    test_shift_parts(par.on(
        hpx::execution::experimental::shared_suspending_fork_join_executor()));
    test_shift_parts(par.on(hpx::execution::parallel_executor()));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
