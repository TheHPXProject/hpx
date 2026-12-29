//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The algorithms that reorder a range only need elements that can be moved.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <compare>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct move_only
{
    move_only() = default;
    explicit move_only(int v)
      : value(std::make_unique<int>(v))
    {
    }

    int get() const
    {
        return value ? *value : -1;
    }

    friend bool operator==(move_only const& lhs, move_only const& rhs)
    {
        return lhs.get() == rhs.get();
    }

    friend auto operator<=>(move_only const& lhs, move_only const& rhs)
    {
        return lhs.get() <=> rhs.get();
    }

    std::unique_ptr<int> value;
};

std::vector<move_only> make_elements(std::size_t size)
{
    std::vector<move_only> result;
    result.reserve(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        result.emplace_back(static_cast<int>(i * 7919 % 10007));
    }
    return result;
}

template <typename ExPolicy>
void test_move_only(ExPolicy const& policy, std::size_t size)
{
    std::vector<move_only> sorted = make_elements(size);
    std::sort(sorted.begin(), sorted.end());

    // the result of an algorithm that keeps all elements
    auto const test_elements = [&](std::vector<move_only>& c) {
        std::sort(c.begin(), c.end());
        HPX_TEST(c == sorted);
    };

    {
        auto c = make_elements(size);
        hpx::make_heap(policy, c.begin(), c.end());
        HPX_TEST(std::is_heap(c.begin(), c.end()));
        test_elements(c);
    }
    {
        auto c = make_elements(size);
        hpx::make_heap(policy, c.begin(), c.end(), std::greater<>{});
        HPX_TEST(std::is_heap(c.begin(), c.end(), std::greater<>{}));
        test_elements(c);
    }

    auto const odd = [](move_only const& v) { return v.get() % 2 != 0; };
    {
        auto c = make_elements(size);
        auto const mid = hpx::partition(policy, c.begin(), c.end(), odd);
        HPX_TEST(std::all_of(c.begin(), mid, odd));
        HPX_TEST(std::none_of(mid, c.end(), odd));
        test_elements(c);
    }
    {
        auto c = make_elements(size);
        auto expected = make_elements(size);
        hpx::stable_partition(policy, c.begin(), c.end(), odd);
        std::stable_partition(expected.begin(), expected.end(), odd);
        HPX_TEST(c == expected);
    }
    {
        auto c = make_elements(size);
        hpx::sort(policy, c.begin(), c.end());
        HPX_TEST(c == sorted);
    }

    for (std::size_t const pos : {std::size_t(0), size / 3, size - 1})
    {
        auto const n = static_cast<std::ptrdiff_t>(pos);
        {
            auto c = make_elements(size);
            hpx::partial_sort(policy, c.begin(), c.begin() + n, c.end());
            HPX_TEST(std::equal(c.begin(), c.begin() + n, sorted.begin()));
            test_elements(c);
        }
        {
            auto c = make_elements(size);
            hpx::nth_element(policy, c.begin(), c.begin() + n, c.end());
            HPX_TEST(c[pos] == sorted[pos]);
            HPX_TEST(std::none_of(c.begin(), c.begin() + n,
                [&](move_only const& v) { return c[pos] < v; }));
            HPX_TEST(std::none_of(c.begin() + n, c.end(),
                [&](move_only const& v) { return v < c[pos]; }));
            test_elements(c);
        }
    }
}

int hpx_main()
{
    // (short ranges, and one the parallel algorithms partition)
    std::vector<std::size_t> const sizes = {1, 2, 23, 1000, 100007};
    for (std::size_t const size : sizes)
    {
        test_move_only(hpx::execution::seq, size);
        test_move_only(hpx::execution::par, size);
        test_move_only(hpx::execution::par_unseq, size);
    }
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
