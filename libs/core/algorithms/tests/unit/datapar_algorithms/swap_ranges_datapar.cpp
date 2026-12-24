//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::swap_ranges with the datapar kernel: the vectorpack policies and the
// others, for element types of several widths, ranges that start at
// different offsets from the alignment of a pack, both overloads, and
// random access and forward iterators

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <numeric>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "../algorithms/test_utils.hpp"

namespace detail = hpx::parallel::detail;

///////////////////////////////////////////////////////////////////////////////
// which ranges the kernel takes
using seq_policy = hpx::execution::sequenced_policy;
using simd_policy = std::decay_t<decltype(hpx::execution::simd)>;

static_assert(detail::datapar_swap_ranges_applies<simd_policy,
    std::vector<int>::iterator, std::vector<int>::iterator>());
static_assert(
    detail::datapar_swap_ranges_applies<simd_policy, double*, double*>());

// not for elements of different types, const or volatile elements, ranges
// that aren't contiguous, or types that aren't arithmetic
static_assert(
    !detail::datapar_swap_ranges_applies<simd_policy, int*, unsigned*>());
static_assert(
    !detail::datapar_swap_ranges_applies<simd_policy, int volatile*, int*>());
static_assert(!detail::datapar_swap_ranges_applies<simd_policy,
    std::vector<int>::iterator, std::deque<int>::iterator>());

struct element
{
    int value;
};
static_assert(
    !detail::datapar_swap_ranges_applies<simd_policy, element*, element*>());

///////////////////////////////////////////////////////////////////////////////
// contiguous_tag: the iterators of the vector (contiguous, the kernel takes
// them), test_iterator with the category of the tag otherwise
// a contiguous iterator over ints with an iter_swap that counts its calls;
// two of its types make a pair of different iterator types, as the
// customization may be one of a pair. The kernel exchanges the elements
// through pointers, which would bypass it, so swap_ranges doesn't take the
// kernel for these.
template <int Tag>
struct counting_swap_iterator
{
    using iterator_concept = std::contiguous_iterator_tag;
    using iterator_category = std::random_access_iterator_tag;
    using value_type = int;
    using element_type = int;
    using difference_type = std::ptrdiff_t;
    using pointer = int*;
    using reference = int&;

    int* p = nullptr;

    int& operator*() const noexcept
    {
        return *p;
    }
    int* operator->() const noexcept
    {
        return p;
    }
    int& operator[](difference_type const n) const noexcept
    {
        return p[n];
    }

    counting_swap_iterator& operator++() noexcept
    {
        ++p;
        return *this;
    }
    counting_swap_iterator operator++(int) noexcept
    {
        return {p++};
    }
    counting_swap_iterator& operator--() noexcept
    {
        --p;
        return *this;
    }
    counting_swap_iterator operator--(int) noexcept
    {
        return {p--};
    }
    counting_swap_iterator& operator+=(difference_type const n) noexcept
    {
        p += n;
        return *this;
    }
    counting_swap_iterator& operator-=(difference_type const n) noexcept
    {
        p -= n;
        return *this;
    }

    friend counting_swap_iterator operator+(
        counting_swap_iterator it, difference_type const n) noexcept
    {
        return {it.p + n};
    }
    friend counting_swap_iterator operator+(
        difference_type const n, counting_swap_iterator it) noexcept
    {
        return {it.p + n};
    }
    friend counting_swap_iterator operator-(
        counting_swap_iterator it, difference_type const n) noexcept
    {
        return {it.p - n};
    }
    friend difference_type operator-(
        counting_swap_iterator lhs, counting_swap_iterator rhs) noexcept
    {
        return lhs.p - rhs.p;
    }
    friend bool operator==(
        counting_swap_iterator const&, counting_swap_iterator const&) = default;
    friend auto operator<=>(
        counting_swap_iterator const&, counting_swap_iterator const&) = default;
};

std::atomic<std::size_t> custom_swaps(0);

template <int Tag1, int Tag2>
void iter_swap(
    counting_swap_iterator<Tag1> lhs, counting_swap_iterator<Tag2> rhs)
{
    ++custom_swaps;
    std::swap(*lhs, *rhs);
}

static_assert(std::contiguous_iterator<counting_swap_iterator<0>>);
static_assert(hpx::traits::is_contiguous_iterator_v<counting_swap_iterator<0>>);

static_assert(hpx::traits::has_custom_iter_swap_v<counting_swap_iterator<0>,
    counting_swap_iterator<1>>);
static_assert(hpx::traits::has_custom_iter_swap_v<counting_swap_iterator<0>,
    counting_swap_iterator<0>>);
static_assert(!hpx::traits::has_custom_iter_swap_v<std::vector<int>::iterator,
    std::vector<int>::iterator>);
static_assert(
    !hpx::traits::has_custom_iter_swap_v<std::vector<int>::iterator, int*>);
static_assert(!hpx::traits::has_custom_iter_swap_v<int*, int*>);

static_assert(!detail::datapar_swap_ranges_applies<simd_policy,
    counting_swap_iterator<0>, counting_swap_iterator<1>>());
static_assert(!detail::datapar_swap_ranges_applies<simd_policy,
    counting_swap_iterator<0>, counting_swap_iterator<0>>());
static_assert(detail::datapar_swap_ranges_applies<simd_policy,
    std::vector<int>::iterator, int*>());

struct contiguous_tag
{
};

template <typename IteratorTag, typename Iter>
auto make_iterator(Iter it)
{
    if constexpr (std::is_same_v<IteratorTag, contiguous_tag>)
    {
        return it;
    }
    else
    {
        return test::test_iterator<Iter, IteratorTag>(it);
    }
}

std::vector<std::size_t> const sizes = {0, 1, 3, 37, 1003, 10007};

// the ranges: 0, 1, 2, ... and 100, 101, ... (wrapping in the narrow
// types), each behind offset elements and before two elements that stay as
// they are. The first and the second ranges are surrounded by different
// values, so that exchanging any of them shows
constexpr int guard1 = 7;
constexpr int guard2 = 9;

template <typename T>
std::vector<T> make_range(
    std::size_t offset, std::size_t size, int first, int guard)
{
    std::vector<T> c(offset + size + 2, static_cast<T>(guard));
    std::iota(c.begin() + static_cast<std::ptrdiff_t>(offset), c.end() - 2,
        static_cast<T>(first));
    return c;
}

// the first ranges start at the first few elements, the second ones at
// other offsets, so that both start before the first aligned pack and are
// aligned differently
template <typename T, typename ExPolicy, typename IteratorTag>
void test_swap_ranges(ExPolicy policy, IteratorTag)
{
    for (std::size_t const size : sizes)
    {
        for (std::size_t offset1 = 0; offset1 != 4; ++offset1)
        {
            for (std::size_t const offset2 : {0, 1, 3})
            {
                auto c1 = make_range<T>(offset1, size, 0, guard1);
                auto c2 = make_range<T>(offset2, size, 100, guard2);
                auto const expected1 =
                    make_range<T>(offset1, size, 100, guard1);
                auto const expected2 = make_range<T>(offset2, size, 0, guard2);

                auto const first1 =
                    c1.begin() + static_cast<std::ptrdiff_t>(offset1);
                auto const first2 =
                    c2.begin() + static_cast<std::ptrdiff_t>(offset2);
                auto const result =
                    hpx::swap_ranges(policy, make_iterator<IteratorTag>(first1),
                        make_iterator<IteratorTag>(c1.end() - 2),
                        make_iterator<IteratorTag>(first2));

                HPX_TEST(result == make_iterator<IteratorTag>(c2.end() - 2));
                HPX_TEST(c1 == expected1);
                HPX_TEST(c2 == expected2);
            }
        }
    }
}

// the overload with two ranges swaps as many elements as the shorter range
// has
template <typename T, typename ExPolicy, typename IteratorTag>
void test_swap_ranges_bounded(ExPolicy policy, IteratorTag)
{
    for (std::size_t const size : sizes)
    {
        std::size_t const shorter = size / 2;
        for (std::size_t offset = 0; offset != 4; ++offset)
        {
            auto c1 = make_range<T>(offset, size, 0, guard1);
            auto c2 = make_range<T>(1, shorter, 100, guard2);

            auto const first1 =
                c1.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const result = hpx::ranges::swap_ranges(policy,
                make_iterator<IteratorTag>(first1),
                make_iterator<IteratorTag>(c1.end() - 2),
                make_iterator<IteratorTag>(c2.begin() + 1),
                make_iterator<IteratorTag>(c2.end() - 2));

            HPX_TEST(result.in1 ==
                make_iterator<IteratorTag>(
                    first1 + static_cast<std::ptrdiff_t>(shorter)));
            HPX_TEST(result.in2 == make_iterator<IteratorTag>(c2.end() - 2));

            // the first range: the second's values, then its own
            auto expected1 = make_range<T>(offset, size, 0, guard1);
            auto const values2 = make_range<T>(0, shorter, 100, guard2);
            std::copy(values2.begin(), values2.end() - 2,
                expected1.begin() + static_cast<std::ptrdiff_t>(offset));
            HPX_TEST(c1 == expected1);
            HPX_TEST(c2 == make_range<T>(1, shorter, 0, guard2));
        }
    }
}

template <typename T, typename ExPolicy, typename IteratorTag>
void test_swap_ranges_async(ExPolicy policy, IteratorTag)
{
    std::size_t const size = 10007;
    auto c1 = make_range<T>(1, size, 0, guard1);
    auto c2 = make_range<T>(0, size, 100, guard2);
    auto f =
        hpx::swap_ranges(policy, make_iterator<IteratorTag>(c1.begin() + 1),
            make_iterator<IteratorTag>(c1.end() - 2),
            make_iterator<IteratorTag>(c2.begin()));
    HPX_TEST(f.get() == make_iterator<IteratorTag>(c2.end() - 2));
    HPX_TEST(c1 == make_range<T>(1, size, 100, guard1));
    HPX_TEST(c2 == make_range<T>(0, size, 0, guard2));
}

// swap_ranges calls the iterators' iter_swap once per element, with every
// policy
template <typename ExPolicy>
void test_swap_ranges_custom_iter_swap(ExPolicy policy)
{
    std::size_t const size = 1003;
    std::vector<int> c1(size);
    std::vector<int> c2(size);
    std::iota(c1.begin(), c1.end(), 0);
    std::iota(c2.begin(), c2.end(), 2000);
    std::vector<int> const expected1 = c2;
    std::vector<int> const expected2 = c1;

    custom_swaps = 0;
    counting_swap_iterator<0> const first1{c1.data()};
    counting_swap_iterator<1> const first2{c2.data()};
    auto const result = hpx::swap_ranges(policy, first1, first1 + size, first2);

    HPX_TEST(result == first2 + size);
    HPX_TEST_EQ(custom_swaps.load(), size);
    HPX_TEST(c1 == expected1);
    HPX_TEST(c2 == expected2);
}

template <typename T, typename IteratorTag>
void test_swap_ranges()
{
    using namespace hpx::execution;

    // the policies other than the vectorpack ones take the kernel where the
    // backend has fast pack operations
    test_swap_ranges<T>(seq, IteratorTag());
    test_swap_ranges<T>(par, IteratorTag());
    test_swap_ranges<T>(simd, IteratorTag());
    test_swap_ranges<T>(par_simd, IteratorTag());

    test_swap_ranges_bounded<T>(seq, IteratorTag());
    test_swap_ranges_bounded<T>(par, IteratorTag());
    test_swap_ranges_bounded<T>(simd, IteratorTag());
    test_swap_ranges_bounded<T>(par_simd, IteratorTag());

    test_swap_ranges_async<T>(par(task), IteratorTag());
    test_swap_ranges_async<T>(simd(task), IteratorTag());
    test_swap_ranges_async<T>(par_simd(task), IteratorTag());

    test_swap_ranges<T>(fixed_size_simd<1>, IteratorTag());
    test_swap_ranges<T>(par_fixed_size_simd<2>, IteratorTag());

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION) ||                             \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
    // packs of 3 and 6 lanes: after the first pack the next ones are not
    // aligned, so the kernel loads and stores them unaligned
    test_swap_ranges<T>(fixed_size_simd<3>, IteratorTag());
    test_swap_ranges<T>(par_fixed_size_simd<6>, IteratorTag());
#endif
}

template <typename T>
void test_swap_ranges()
{
    test_swap_ranges<T, contiguous_tag>();
    test_swap_ranges<T, std::random_access_iterator_tag>();
    test_swap_ranges<T, std::forward_iterator_tag>();
}

int hpx_main()
{
    test_swap_ranges_custom_iter_swap(hpx::execution::seq);
    test_swap_ranges_custom_iter_swap(hpx::execution::par);
    test_swap_ranges_custom_iter_swap(hpx::execution::simd);
    test_swap_ranges_custom_iter_swap(hpx::execution::par_simd);

    test_swap_ranges<std::int8_t>();
    test_swap_ranges<std::uint8_t>();
    test_swap_ranges<std::int16_t>();
    test_swap_ranges<int>();
    test_swap_ranges<std::uint32_t>();
    test_swap_ranges<std::int64_t>();
    test_swap_ranges<float>();
    test_swap_ranges<double>();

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
