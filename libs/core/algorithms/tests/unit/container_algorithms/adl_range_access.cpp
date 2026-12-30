//  Copyright (c) 2026 Rahul Samant
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/memory.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <ranges>

// A range whose begin and end can only be found by argument-dependent lookup.
template <typename Iter>
struct adl_range
{
    Iter first;
    Iter last;

    friend Iter begin(adl_range const& r)
    {
        return r.first;
    }

    friend Iter end(adl_range const& r)
    {
        return r.last;
    }
};

static_assert(std::ranges::range<adl_range<int*>>);

template <typename... Policy>
void test_scans(Policy... policy)
{
    std::array<int, 3> const input{{1, 2, 3}};
    adl_range r{input.begin(), input.end()};
    std::array<int, 3> out{};
    auto const twice = [](int x) { return 2 * x; };
    auto const check = [&](auto result, std::array<int, 3> expected) {
        HPX_TEST(result.in == input.end());
        HPX_TEST(result.out == out.end());
        HPX_TEST(out == expected);
    };

    check(
        hpx::ranges::exclusive_scan(policy..., r, out.begin(), 1), {{1, 2, 4}});
    check(hpx::ranges::inclusive_scan(policy..., r, out.begin()), {{1, 3, 6}});
    check(hpx::ranges::inclusive_scan(
              policy..., r, out.begin(), std::plus<>{}, 1),
        {{2, 4, 7}});
    check(hpx::ranges::transform_exclusive_scan(
              policy..., r, out.begin(), 1, std::plus<>{}, twice),
        {{1, 3, 7}});
    check(hpx::ranges::transform_inclusive_scan(
              policy..., r, out.begin(), std::plus<>{}, twice),
        {{2, 6, 12}});
    check(hpx::ranges::transform_inclusive_scan(
              policy..., r, out.begin(), std::plus<>{}, twice, 1),
        {{3, 7, 13}});
}

template <typename... Policy>
void test_algorithms(Policy... policy)
{
    std::array<int, 3> a{{3, 1, 2}};
    std::array<int, 3> b{{4, 5, 6}};
    adl_range left{a.begin(), a.end()};
    adl_range right{b.begin(), b.end()};

    HPX_TEST(hpx::ranges::lexicographical_compare(policy..., left, right));
    HPX_TEST(
        hpx::ranges::nth_element(policy..., left, a.begin() + 1) == a.end());
    HPX_TEST_EQ(a[1], 2);

    auto const swapped = hpx::ranges::swap_ranges(policy..., left, right);
    HPX_TEST(swapped.in1 == a.end());
    HPX_TEST(swapped.in2 == b.end());
    HPX_TEST_EQ(b[1], 2);

    HPX_TEST(hpx::ranges::shift_left(policy..., left, 1) == a.end() - 1);
    HPX_TEST_EQ(a[0], 5);
    HPX_TEST_EQ(a[1], 6);
    HPX_TEST(hpx::ranges::shift_right(policy..., left, 1) == a.begin() + 1);
    HPX_TEST_EQ(a[1], 5);
    HPX_TEST_EQ(a[2], 6);
}

template <typename... Policy>
void test_uninitialized(Policy... policy)
{
    std::array<int, 3> input{{1, 2, 3}};
    adl_range src{input.begin(), input.end()};
    std::allocator<int> alloc;
    auto* storage = alloc.allocate(input.size());
    adl_range dest{storage, storage + input.size()};

    auto const copied = hpx::ranges::uninitialized_copy(policy..., src, dest);
    HPX_TEST(copied.in == src.last);
    HPX_TEST(copied.out == dest.last);
    HPX_TEST(std::ranges::equal(src, dest));
    std::destroy(dest.first, dest.last);

    auto const moved = hpx::ranges::uninitialized_move(policy..., src, dest);
    HPX_TEST(moved.in == src.last);
    HPX_TEST(moved.out == dest.last);
    HPX_TEST(std::ranges::equal(src, dest));
    std::destroy(dest.first, dest.last);

    HPX_TEST(hpx::ranges::uninitialized_fill(policy..., dest, 7) == dest.last);
    HPX_TEST(std::ranges::all_of(dest, [](int x) { return x == 7; }));
    std::destroy(dest.first, dest.last);

    HPX_TEST(hpx::ranges::uninitialized_default_construct(policy..., dest) ==
        dest.last);
    std::destroy(dest.first, dest.last);

    HPX_TEST(hpx::ranges::uninitialized_value_construct(policy..., dest) ==
        dest.last);
    HPX_TEST(std::ranges::all_of(dest, [](int x) { return x == 0; }));
    std::destroy(dest.first, dest.last);
    alloc.deallocate(storage, input.size());
}

int hpx_main()
{
    test_scans();
    test_scans(hpx::execution::par);
    test_algorithms();
    test_algorithms(hpx::execution::par);
    test_uninitialized();
    test_uninitialized(hpx::execution::par);
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
