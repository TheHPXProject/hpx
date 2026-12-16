//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// fill and fill_n store the value with memset where all bytes of the value,
// converted to the element type, are the same (see
// hpx::traits::pointer_fill_category); the results are those of the
// element-wise assignment, for all policies, values whose bytes differ, and
// iterators that memset can't fill.

#include <hpx/algorithm.hpp>
#if defined(HPX_HAVE_DATAPAR)
#include <hpx/datapar.hpp>
#endif
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/compute_local.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <limits>
#include <list>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
enum class small_enum : std::uint8_t
{
    a = 0x5a,
    b = 0xa5
};

enum int_enum : int
{
    zero = 0,
    one = 1
};

using hpx::traits::general_pointer_tag;
using hpx::traits::pointer_fill_category_t;
using hpx::traits::trivially_copyable_pointer_tag;

template <typename Iter, typename T>
inline constexpr bool memset_category_v =
    std::is_same_v<pointer_fill_category_t<Iter, T>,
        trivially_copyable_pointer_tag>;

// contiguous elements whose objects are their bytes, values the assignment
// converts as a static_cast does
static_assert(memset_category_v<char*, char>);
static_assert(memset_category_v<std::vector<int>::iterator, int>);
static_assert(memset_category_v<std::vector<int>::iterator, short>);
static_assert(memset_category_v<std::vector<double>::iterator, float>);
static_assert(memset_category_v<bool*, int>);
static_assert(memset_category_v<std::byte*, std::byte>);
static_assert(memset_category_v<small_enum*, small_enum>);
static_assert(memset_category_v<int_enum*, int_enum>);

// not: other iterators, padding bits, a value of another type than an
// enumeration, volatile elements
static_assert(!memset_category_v<std::deque<char>::iterator, char>);
static_assert(!memset_category_v<std::list<int>::iterator, int>);
static_assert(!memset_category_v<long double*, long double>);
static_assert(!memset_category_v<int_enum*, int>);
static_assert(!memset_category_v<int volatile*, int>);
static_assert(!memset_category_v<char volatile*, char>);
static_assert(!memset_category_v<double volatile*, double>);
static_assert(!memset_category_v<small_enum volatile*, small_enum>);
static_assert(!memset_category_v<int**, int*>);

// not: volatile values, the element-wise assignment reads them once per
// element
static_assert(!memset_category_v<int*, int volatile>);
static_assert(!memset_category_v<char*, char const volatile>);

///////////////////////////////////////////////////////////////////////////////
// Arrays of size elements set to init (not std::vector, which stores bits for
// bool).
template <typename T>
std::unique_ptr<T[]> make_array(std::size_t const size, T const init)
{
    auto a = std::make_unique<T[]>(size);
    std::fill_n(a.get(), size, init);
    return a;
}

// The same bytes as the element-wise assignment (-0.0 and 0.0 compare equal).
// A long double may have padding bytes, which an assignment doesn't have to
// write: its values and signs are compared instead.
template <typename T>
bool same_bytes(std::unique_ptr<T[]> const& a, std::unique_ptr<T[]> const& b,
    std::size_t const size)
{
    if constexpr (std::is_same_v<T, long double>)
    {
        return std::equal(a.get(), a.get() + size, b.get(),
            [](long double const x, long double const y) {
                return x == y && std::signbit(x) == std::signbit(y);
            });
    }
    else
    {
        return std::memcmp(a.get(), b.get(), size * sizeof(T)) == 0;
    }
}

// Fills the elements but the first and the last one of an array of size + 2
// elements with fill and with fill_n, and compares with the assignment.
template <typename T, typename ExPolicy, typename V>
void test_fill_value(ExPolicy const& policy, V const value, T const init)
{
    for (std::size_t const size : {0, 1, 7, 1000, 100007})
    {
        auto const expected = make_array(size + 2, init);
        for (std::size_t i = 1; i != size + 1; ++i)
        {
            expected[i] = value;
        }

        auto const v = make_array(size + 2, init);
        hpx::fill(policy, v.get() + 1, v.get() + size + 1, value);
        HPX_TEST(same_bytes(v, expected, size + 2));

        auto const w = make_array(size + 2, init);
        auto const result = hpx::fill_n(policy, w.get() + 1, size, value);
        HPX_TEST(result == w.get() + size + 1);
        HPX_TEST(same_bytes(w, expected, size + 2));
    }
}

template <typename ExPolicy>
void test_fill_values(ExPolicy const& policy)
{
    // memset: values of 1-byte types, zero, all bytes set
    test_fill_value<char>(policy, 'x', 'a');
    test_fill_value<signed char>(
        policy, static_cast<signed char>(-1), static_cast<signed char>(1));
    test_fill_value<unsigned char>(
        policy, static_cast<unsigned char>(200), static_cast<unsigned char>(1));
    test_fill_value<bool>(policy, true, false);
    test_fill_value<bool>(policy, 2, false);
    test_fill_value<std::byte>(policy, std::byte{0xab}, std::byte{0});
    test_fill_value<small_enum>(policy, small_enum::b, small_enum::a);
    test_fill_value<int>(policy, 0, 5);
    test_fill_value<int>(policy, -1, 5);
    test_fill_value<int>(policy, static_cast<short>(-1), 5);
    test_fill_value<int>(policy, 0x01010101, 5);
    test_fill_value<int_enum>(policy, int_enum::zero, int_enum::one);
    test_fill_value<std::int64_t>(policy, -1, 5);
    test_fill_value<std::uint16_t>(policy, static_cast<std::uint16_t>(0x0101),
        static_cast<std::uint16_t>(5));
    test_fill_value<float>(policy, 0.0f, 1.0f);
    test_fill_value<double>(policy, 0.0, 1.0);

    // the element-wise assignment: values whose bytes differ
    test_fill_value<int>(policy, 3, 5);
    test_fill_value<int>(policy, 0x01010102, 5);
    test_fill_value<int_enum>(policy, int_enum::one, int_enum::zero);
    test_fill_value<float>(policy, 1.5f, 1.0f);
    test_fill_value<double>(policy, -0.0, 1.0);
    test_fill_value<double>(policy, 2.5, 1.0);
    test_fill_value<long double>(policy, 0.0L, 1.0L);
}

// iterators that memset can't fill
template <typename ExPolicy>
void test_fill_other_iterators(ExPolicy const& policy)
{
    std::deque<char> d(1000, 'a');
    hpx::fill(policy, d.begin(), d.end(), 'x');
    HPX_TEST(std::all_of(d.begin(), d.end(), [](char c) { return c == 'x'; }));

    auto const result = hpx::fill_n(policy, d.begin(), d.size(), 'y');
    HPX_TEST(result == d.end());
    HPX_TEST(std::all_of(d.begin(), d.end(), [](char c) { return c == 'y'; }));

    // volatile elements are stored element-wise
    std::size_t const size = 1000;
    auto const a = std::make_unique<int volatile[]>(size);
    hpx::fill(policy, a.get(), a.get() + size, 0);
    HPX_TEST(std::all_of(
        a.get(), a.get() + size, [](int const volatile& i) { return i == 0; }));

    auto const end = hpx::fill_n(policy, a.get(), size, -1);
    HPX_TEST(end == a.get() + size);
    HPX_TEST(std::all_of(a.get(), a.get() + size,
        [](int const volatile& i) { return i == -1; }));
}

// A sentinel whose distance to the iterator throws.
struct throwing_sentinel
{
    int* end = nullptr;

    friend bool operator==(int* it, throwing_sentinel const& s) noexcept
    {
        return it == s.end;
    }

    friend std::ptrdiff_t operator-(throwing_sentinel const&, int*)
    {
        throw std::runtime_error("throwing_sentinel");
    }

    friend std::ptrdiff_t operator-(int*, throwing_sentinel const&)
    {
        throw std::runtime_error("throwing_sentinel");
    }
};

static_assert(std::sized_sentinel_for<throwing_sentinel, int*>);

template <typename ExPolicy>
void test_fill_edge_cases(ExPolicy const& policy)
{
    std::size_t const size = 1000;

    // no element: memset is done without converting the value (the element
    // type may not hold it)
    auto const a = make_array(size, 5);
    double const inf = std::numeric_limits<double>::infinity();
    HPX_TEST(hpx::parallel::detail::fill_n_memset(a.get(), 0, inf));
    HPX_TEST(hpx::parallel::detail::fill_memset(a.get(), a.get(), inf));
    HPX_TEST(hpx::fill_n(policy, a.get(), 0, 0) == a.get());
    HPX_TEST(
        std::all_of(a.get(), a.get() + size, [](int i) { return i == 5; }));

    // a volatile value is stored element-wise
    int volatile value = 0;
    hpx::fill(policy, a.get(), a.get() + size, value);
    HPX_TEST(
        std::all_of(a.get(), a.get() + size, [](int i) { return i == 0; }));

    value = -1;
    HPX_TEST(hpx::fill_n(policy, a.get(), size, value) == a.get() + size);
    HPX_TEST(
        std::all_of(a.get(), a.get() + size, [](int i) { return i == -1; }));
}

// the exception of the distance of a sentinel leaves the algorithm
void test_fill_throwing_sentinel()
{
    std::size_t const size = 1000;
    auto const a = make_array(size, 5);

    bool caught = false;
    try
    {
        hpx::ranges::fill(a.get(), throwing_sentinel{a.get() + size}, 0);
    }
    catch (...)
    {
        caught = true;
    }
    HPX_TEST(caught);

    caught = false;
    try
    {
        hpx::ranges::fill(
            hpx::execution::seq, a.get(), throwing_sentinel{a.get() + size}, 0);
    }
    catch (...)
    {
        caught = true;
    }
    HPX_TEST(caught);
}

int hpx_main()
{
    using namespace hpx::execution;

    test_fill_values(seq);
    test_fill_values(par);
    test_fill_values(par_unseq);

    test_fill_other_iterators(seq);
    test_fill_other_iterators(par);

    test_fill_edge_cases(seq);
    test_fill_edge_cases(par);
#if defined(HPX_HAVE_DATAPAR)
    test_fill_edge_cases(simd);
#endif
    test_fill_throwing_sentinel();

    // the bulk execution of the fork-join executors returns nothing
    test_fill_values(
        par.on(hpx::execution::experimental::fork_join_executor()));
    test_fill_values(
        par.on(hpx::execution::experimental::block_fork_join_executor()));

#if defined(HPX_HAVE_DATAPAR)
    test_fill_values(simd);
    test_fill_values(par_simd);
#endif

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
