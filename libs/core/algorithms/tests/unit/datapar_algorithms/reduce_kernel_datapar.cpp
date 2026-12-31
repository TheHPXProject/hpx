//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// reduce and transform_reduce run a kernel on packs where the functions may be
// called with packs (the vectorpack policies say so for all functions, for the
// others the functions are known or marked with hpx::simd_safe) and where the
// operation allows it. Check which calls do, the results against a loop over
// the elements, and the number of elements a call of the functions handles.
// (With the emulation, the policies other than the vectorpack ones keep the
// element-wise loop.)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;
namespace traits = hpx::traits;

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using unseq_policy = hpx::execution::unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

// Functions HPX knows nothing about: those it knows (detail::plus,
// detail::square) may be called with packs without a mark.
struct user_square
{
    template <typename T>
    constexpr auto operator()(T const& x) const
    {
        return x * x;
    }
};

struct user_add
{
    template <typename T>
    constexpr T operator()(T const& a, T const& b) const
    {
        return a + b;
    }
};

// takes elements only
struct scalar_add
{
    constexpr double operator()(double a, double b) const
    {
        return a + b;
    }
};

// can't be copied
struct move_only_square
{
    move_only_square() = default;
    move_only_square(move_only_square&&) = default;
    move_only_square& operator=(move_only_square&&) = default;

    template <typename T>
    constexpr auto operator()(T const& x) const
    {
        return x * x;
    }
};

// gives the sum for elements that aren't const and for packs, the difference
// for const elements
struct sum_of_mutable
{
    template <typename T>
    constexpr auto operator()(T&& a, T&& b) const
    {
        if constexpr (std::is_same_v<T, double const&>)
            return a - b;
        else
            return a + b;
    }
};

// takes packs as lvalues only
struct lvalue_square
{
    template <typename T>
    constexpr auto operator()(T const& x) const
    {
        return x * x;
    }

    template <typename T>
        requires(!std::is_reference_v<T> && !std::is_const_v<T> &&
                    !std::is_arithmetic_v<T>)
    void operator()(T&&) const = delete;
};

// gives the square for const elements and for packs
struct square_of_const
{
    template <typename T>
    constexpr auto operator()(T&& x) const
    {
        if constexpr (std::is_same_v<T, double&>)
            return x;
        else
            return x * x;
    }
};

// takes packs as lvalues only
struct lvalue_add
{
    template <typename T>
    constexpr T operator()(T const& a, T const& b) const
    {
        return a + b;
    }

    template <typename T>
        requires(!std::is_reference_v<T> && !std::is_const_v<T> &&
                    !std::is_arithmetic_v<T>)
    void operator()(T const&, T&&) const = delete;
};

// noexcept for const elements and for packs, throws for other elements
struct throwing_for_mutable
{
    template <typename T>
    T operator()(T const& a, T const& b) noexcept
    {
        return a + b;
    }

    double operator()(double&, double)
    {
        throw std::runtime_error("throwing_for_mutable");
    }
};

// throws for elements
struct throwing_add
{
    template <typename T>
    T operator()(T const& a, T const& b) const
    {
        if constexpr (std::is_same_v<T, double>)
        {
            throw std::runtime_error("throwing_add");
        }
        return a + b;
    }
};

// adds two values of the same type, and one more for a wider second operand:
// binary_operation_of says plus for two values of its own type, which says
// nothing about the wider results of a conversion
struct plus_with_carry
{
    template <typename T, typename U>
    constexpr auto operator()(T const& a, U const& b) const
    {
        if constexpr (sizeof(U) > sizeof(T))
        {
            return a + b + 1;
        }
        else
        {
            return a + b;
        }
    }
};

template <typename T>
struct hpx::traits::binary_operation_of<plus_with_carry, T>
  : std::integral_constant<hpx::traits::binary_operation,
        hpx::traits::binary_operation::plus>
{
};

using marked_square = decltype(hpx::simd_safe(user_square{}));
using wrapped_plus = decltype(hpx::nano_task(std::plus<>{}));
using marked_add = decltype(hpx::simd_safe(user_add{}));

template <typename ExPolicy, typename T, typename Reduce = std::plus<>,
    typename Convert = hpx::identity, typename... Iters>
constexpr bool applies =
    detail::datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iters...>();

template <typename ExPolicy, typename T, typename Reduce = std::plus<>,
    typename Convert = hpx::identity>
constexpr bool kernel = applies<ExPolicy, T, Reduce, Convert, T const*>;

///////////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
inline constexpr bool takes_kernel = false;
#else
inline constexpr bool takes_kernel = true;
#endif

// known operations, for the types they are known for
static_assert(kernel<seq_policy, int> == takes_kernel);
static_assert(kernel<par_policy, double, std::plus<double>> == takes_kernel);
static_assert(kernel<seq_policy, std::uint8_t> == takes_kernel);
static_assert(kernel<seq_policy, float, std::multiplies<>> == takes_kernel);
static_assert(kernel<seq_policy, unsigned, std::bit_xor<>> == takes_kernel);
static_assert(applies<seq_policy, int, std::plus<>, hpx::identity,
                  std::vector<int>::iterator> == takes_kernel);
static_assert(applies<seq_policy, double, std::plus<>, std::multiplies<>,
                  double*, double const*> == takes_kernel);
static_assert(
    kernel<seq_policy, double, std::plus<>, std::negate<>> == takes_kernel);
static_assert(
    kernel<par_policy, int, std::plus<>, std::negate<int>> == takes_kernel);
static_assert(kernel<seq_policy, unsigned, std::bit_xor<>, std::bit_not<>> ==
    takes_kernel);
static_assert(
    kernel<seq_policy, double, detail::plus, detail::square> == takes_kernel);
// a conversion that gives a wider integer than T for elements (x * x on
// std::uint8_t is an int): the loop wraps every step back to T as the lanes do
static_assert(kernel<seq_policy, std::uint8_t, std::plus<>, detail::square> ==
    takes_kernel);
static_assert(!kernel<seq_policy, int, std::plus<long long>>);
static_assert(!kernel<seq_policy, int, std::plus<>, std::negate<long long>>);

// marked functions, also in and around other annotations
static_assert(!kernel<seq_policy, double, std::plus<>, user_square>);
static_assert(
    kernel<seq_policy, double, std::plus<>, marked_square> == takes_kernel);
static_assert(
    kernel<par_policy, double, marked_add, marked_square> == takes_kernel);
static_assert(!kernel<seq_policy, double, user_add>);
static_assert(kernel<seq_policy, double, std::plus<>,
                  decltype(hpx::nano_task(marked_square{}))> == takes_kernel);
static_assert(kernel<seq_policy, double, std::plus<>,
                  decltype(hpx::simd_safe(hpx::nano_task(user_square{})))> ==
    takes_kernel);

// what an operation does and whether it may be called with packs are two
// questions: an operation that is known but not safe keeps the loop
static_assert(traits::binary_operation_of_v<detail::add_elements, int> ==
    traits::binary_operation::plus);
static_assert(!kernel<seq_policy, int, detail::add_elements>);

// a known operation that depends on the order keeps the loop, marked or not
static_assert(!kernel<seq_policy, int, std::minus<>>);
static_assert(
    !kernel<seq_policy, int, decltype(hpx::simd_safe(std::minus<>{}))>);
static_assert(!kernel<simd_policy, int, std::minus<>>);

// not where a step is computed in another type than in the loop
static_assert(
    !applies<seq_policy, long long, std::plus<>, hpx::identity, int const*>);
static_assert(
    !applies<seq_policy, int, std::plus<>, marked_square, std::uint8_t const*>);
static_assert(!applies<simd_policy, std::int64_t, std::plus<>, hpx::identity,
    std::int8_t const*>);

// not for ranges that can't be loaded as packs
static_assert(!kernel<seq_policy, bool, std::bit_or<>>);
static_assert(!kernel<seq_policy, std::string>);
static_assert(!applies<seq_policy, int, std::plus<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(
    !applies<seq_policy, int, std::plus<>, hpx::identity, int const volatile*>);
static_assert(!applies<seq_policy, double, std::plus<>, std::multiplies<>,
    double const*, float const*>);

// the vectorpack policies need no mark, the unsequenced have their own loops
static_assert(kernel<simd_policy, double>);
static_assert(kernel<simd_policy, double, user_add, user_square>);
static_assert(kernel<par_simd_policy, int, user_add>);
static_assert(!kernel<unseq_policy, int>);

// but not for a reduction that takes elements only
static_assert(!kernel<simd_policy, double, scalar_add>);

// the kernel copies the functions
static_assert(!kernel<seq_policy, double, std::plus<>, move_only_square>);
static_assert(!kernel<seq_policy, double, std::plus<>,
    hpx::simd_safe_function<move_only_square>>);
static_assert(!kernel<simd_policy, double, std::plus<>, move_only_square>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T, 0>>;

// small values: all sums are exact for the floating point types
template <typename T>
std::vector<T> make_values(std::size_t const size, std::size_t const step)
{
    std::vector<T> v(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        v[i] = static_cast<T>((i * step) % 11 + 1);
    }
    return v;
}

template <typename ExPolicy, typename T>
void test_range(ExPolicy const& policy, std::vector<T> const& a,
    std::vector<T> const& b, std::size_t const offset, std::size_t const count)
{
    auto const first = a.begin() + static_cast<std::ptrdiff_t>(offset);
    auto const last = first + static_cast<std::ptrdiff_t>(count);
    auto const first2 = b.begin() + static_cast<std::ptrdiff_t>(offset);

    T sum = T(3), negated = T(3), squares = T(3), products = T(3);
    T complements = T(3);
    T smallest = T(100), largest = T(0);
    for (std::size_t i = offset; i != offset + count; ++i)
    {
        sum = static_cast<T>(sum + a[i]);
        negated = static_cast<T>(negated - a[i]);
        if constexpr (std::is_integral_v<T>)
        {
            complements = static_cast<T>(complements ^ ~a[i]);
        }
        squares = static_cast<T>(squares + a[i] * a[i]);
        products = static_cast<T>(products + a[i] * b[i]);
        smallest = (std::min) (smallest, a[i]);
        largest = (std::max) (largest, a[i]);
    }

    HPX_TEST_EQ(hpx::reduce(policy, first, last, T(3)), sum);
    HPX_TEST_EQ(hpx::reduce(policy, first, last, T(3), std::plus<T>()), sum);
    HPX_TEST_EQ(
        hpx::reduce(policy, first, last, T(3), hpx::simd_safe(user_add{})),
        sum);
    HPX_TEST_EQ(hpx::reduce(policy, first, last, T(100), detail::min_of<T>()),
        smallest);
    HPX_TEST_EQ(
        hpx::reduce(policy, first, last, T(0), detail::max_of<T>()), largest);

    HPX_TEST_EQ(hpx::transform_reduce(policy, first, last, T(3), std::plus<>(),
                    hpx::simd_safe(user_square{})),
        squares);
    HPX_TEST_EQ(hpx::transform_reduce(policy, first, last, T(3),
                    hpx::simd_safe(user_add{}),
                    hpx::nano_task(hpx::simd_safe(user_square{}))),
        squares);
    HPX_TEST_EQ(hpx::transform_reduce(
                    policy, first, last, T(3), std::plus<>(), detail::square()),
        squares);
    HPX_TEST_EQ(hpx::transform_reduce(
                    policy, first, last, T(3), std::plus<>(), std::negate<>()),
        negated);
    HPX_TEST_EQ(hpx::transform_reduce(
                    policy, first, last, T(3), std::plus<>(), std::negate<T>()),
        negated);
    if constexpr (std::is_integral_v<T>)
    {
        HPX_TEST_EQ(hpx::transform_reduce(policy, first, last, T(3),
                        std::bit_xor<>(), std::bit_not<>()),
            complements);
    }
    HPX_TEST_EQ(
        hpx::transform_reduce(policy, first, last, first2, T(3)), products);
    HPX_TEST_EQ(hpx::transform_reduce(policy, first, last, first2, T(3),
                    std::plus<>(), std::multiplies<>()),
        products);
}

// all counts up to ten packs, at several offsets into a pack
template <typename T, typename ExPolicy>
void test_small(ExPolicy const& policy)
{
    std::size_t const max_count = 10 * lanes_of<T> + 3;
    auto const a = make_values<T>(max_count + 3, 7);
    auto const b = make_values<T>(max_count + 3, 3);
    for (std::size_t offset = 0; offset != 3; ++offset)
    {
        for (std::size_t count = 0; count <= max_count; ++count)
        {
            test_range(policy, a, b, offset, count);
        }
    }
}

template <typename T>
void test_type()
{
    test_small<T>(hpx::execution::seq);
    test_small<T>(hpx::execution::simd);

    auto const a = make_values<T>(100003, 7);
    auto const b = make_values<T>(100003, 3);
    test_range(hpx::execution::par, a, b, 1, 100001);
    test_range(hpx::execution::par_simd, a, b, 1, 100001);
}

///////////////////////////////////////////////////////////////////////////////
// with the vectorpack policies, functions that aren't marked, also with a
// given number of lanes
void test_vectorpack()
{
    auto const a = make_values<double>(1003, 7);
    double expected = 0.0;
    for (double const x : a)
    {
        expected += x * x;
    }

    HPX_TEST_EQ(hpx::transform_reduce(hpx::execution::simd, a.begin(), a.end(),
                    0.0, user_add{}, user_square{}),
        expected);
    HPX_TEST_EQ(hpx::transform_reduce(hpx::execution::par_simd, a.begin(),
                    a.end(), 0.0, user_add{}, user_square{}),
        expected);
}

// products of two elements that are wider than the elements (int for short)
// products and squares of narrow integers summed in their own type: the
// conversion gives an int for elements, the lanes compute in T, and both wrap
// to the same value (the reference computes in long long and wraps each step)
template <typename T>
void test_wrapping()
{
    static_assert(applies<seq_policy, T, std::plus<>, std::multiplies<>,
                      T const*, T const*> == takes_kernel);
    static_assert(applies<par_policy, T, detail::plus, detail::multiplies,
                      T const*, T const*> == takes_kernel);
    static_assert(
        kernel<seq_policy, T, std::plus<>, detail::square> == takes_kernel);
    static_assert(applies<seq_policy, T, std::bit_xor<>, std::multiplies<>,
                      T const*, T const*> == takes_kernel);
    static_assert(
        applies<seq_policy, T, std::plus<>, std::minus<>, T const*, T const*> ==
        takes_kernel);

    // the minimum and the maximum compare the wide values, a wider result
    // type than the elements' needs wider lanes
    static_assert(!applies<seq_policy, T, detail::min_of<T>, std::multiplies<>,
        T const*, T const*>);
    static_assert(
        !applies<seq_policy, T, detail::max_of<T>, detail::square, T const*>);
    static_assert(!applies<seq_policy, int, std::plus<>, std::multiplies<>,
        T const*, T const*>);
    static_assert(!applies<seq_policy, T, std::plus<>, std::divides<>, T const*,
        T const*>);

    // the other reductions the wrapping path takes, one behind a wrapper
    static_assert(applies<seq_policy, T, std::bit_and<>, std::multiplies<>,
                      T const*, T const*> == takes_kernel);
    static_assert(applies<seq_policy, T, std::bit_or<T>, std::multiplies<>,
                      T const*, T const*> == takes_kernel);
    static_assert(
        applies<seq_policy, T, detail::multiplies, detail::square, T const*> ==
        takes_kernel);
    static_assert(applies<seq_policy, T, wrapped_plus, std::multiplies<>,
                      T const*, T const*> == takes_kernel);

    // a reduction that says what it does with two values of T only
    static_assert(
        !applies<seq_policy, T, plus_with_carry, detail::square, T const*>);
    static_assert(applies<seq_policy, T, std::plus<T>, std::multiplies<>,
                      T const*, T const*> == takes_kernel);

    // (products of unsigned short stay below INT_MAX, as the scalar loop
    // computes them in int)
    constexpr long long low = std::is_signed_v<T> ?
        static_cast<long long>((std::numeric_limits<T>::min)()) :
        0;
    constexpr long long high = sizeof(T) == 2 && !std::is_signed_v<T> ?
        46340 :
        static_cast<long long>((std::numeric_limits<T>::max)());
    std::mt19937 gen(42);
    std::uniform_int_distribution<long long> dist(low, high);

    for (std::size_t const size :
        {std::size_t(0), std::size_t(1), std::size_t(lanes_of<T> + 1),
            std::size_t(1003), std::size_t(100003)})
    {
        std::vector<T> a(size), b(size);
        for (std::size_t i = 0; i != size; ++i)
        {
            a[i] = static_cast<T>(dist(gen));
            b[i] = static_cast<T>(dist(gen));
        }

        T products = T(3), squares = T(3), differences = T(3);
        T bits = T(3), carried = T(3);
        for (std::size_t i = 0; i != size; ++i)
        {
            // (the values of signed char elements are meant)
            // NOLINTNEXTLINE(bugprone-signed-char-misuse)
            long long const x = a[i];
            // NOLINTNEXTLINE(bugprone-signed-char-misuse)
            long long const y = b[i];
            products = static_cast<T>(products + x * y);
            squares = static_cast<T>(squares + x * x);
            differences = static_cast<T>(differences + (x - y));
            bits = static_cast<T>(bits ^ static_cast<T>(x * y));
            carried = static_cast<T>(carried + x * x + 1);
        }

        auto const check_wrapping = [&](auto const& policy) {
            HPX_TEST_EQ(hpx::transform_reduce(
                            policy, a.begin(), a.end(), b.begin(), T(3)),
                products);
            HPX_TEST_EQ(
                hpx::transform_reduce(policy, a.begin(), a.end(), b.begin(),
                    T(3), std::plus<>(), std::multiplies<>()),
                products);
            HPX_TEST_EQ(hpx::transform_reduce(policy, a.begin(), a.end(), T(3),
                            std::plus<>(), detail::square()),
                squares);
            HPX_TEST_EQ(hpx::transform_reduce(policy, a.begin(), a.end(),
                            b.begin(), T(3), std::plus<>(), std::minus<>()),
                differences);
            HPX_TEST_EQ(
                hpx::transform_reduce(policy, a.begin(), a.end(), b.begin(),
                    T(3), std::bit_xor<>(), std::multiplies<>()),
                bits);
            HPX_TEST_EQ(
                hpx::transform_reduce(policy, a.begin(), a.end(), b.begin(),
                    T(3), detail::plus(), detail::multiplies()),
                products);
            HPX_TEST_EQ(
                hpx::transform_reduce(policy, a.begin(), a.end(), b.begin(),
                    T(3), wrapped_plus(), std::multiplies<>()),
                products);
        };
        check_wrapping(hpx::execution::seq);
        check_wrapping(hpx::execution::par);

        // (the carry makes the reduction depend on the grouping: sequenced)
        HPX_TEST_EQ(hpx::transform_reduce(hpx::execution::seq, a.begin(),
                        a.end(), T(3), plus_with_carry(), detail::square()),
            carried);

        // bit_and, bit_or and the product of squares with sentinels: every
        // element but one gives the neutral value, so a result that misses
        // that element differs, and the values stay small (the scalar loop
        // multiplies in int); the probes include both sides of the first
        // pack boundary
        if (size == 0)
        {
            continue;
        }
        for (std::size_t const probe :
            {std::size_t(0), lanes_of<T> - 1, lanes_of<T>, size / 2, size - 1})
        {
            if (probe >= size)
            {
                continue;
            }
            int const bit = static_cast<int>(probe % (8 * sizeof(T)));
            T const all = static_cast<T>(~0);
            std::vector<T> const ones(size, T(1));

            std::vector<T> and_values(size, all);
            and_values[probe] = static_cast<T>(all ^ (1 << bit));
            std::vector<T> or_values(size, T(0));
            or_values[probe] = static_cast<T>(1 << bit);
            std::vector<T> squares_values = ones;
            squares_values[probe] = T(3);

            auto const check_sentinels = [&](auto const& policy) {
                HPX_TEST_EQ(hpx::transform_reduce(policy, ones.begin(),
                                ones.end(), and_values.begin(), all,
                                std::bit_and<>(), std::multiplies<>()),
                    and_values[probe]);
                HPX_TEST_EQ(hpx::transform_reduce(policy, ones.begin(),
                                ones.end(), or_values.begin(), T(0),
                                std::bit_or<T>(), std::multiplies<>()),
                    or_values[probe]);
                HPX_TEST_EQ(hpx::transform_reduce(policy,
                                squares_values.begin(), squares_values.end(),
                                T(1), detail::multiplies(), detail::square()),
                    T(9));
            };
            check_sentinels(hpx::execution::seq);
            check_sentinels(hpx::execution::par);
        }
    }
}

void test_narrow()
{
    std::vector<short> a(103), b(103);
    long long expected = 100;
    for (std::size_t i = 0; i != a.size(); ++i)
    {
        a[i] = static_cast<short>(103 - i % 7);
        b[i] = static_cast<short>(i % 5 - 2);
        expected = (std::min) (expected, static_cast<long long>(a[i] * b[i]));
    }

    static_assert(applies<seq_policy, short, detail::min_of<short>,
                      std::multiplies<short>, short const*, short const*> ==
        takes_kernel);
    HPX_TEST_EQ(hpx::transform_reduce(hpx::execution::seq, a.begin(), a.end(),
                    b.begin(), short(100), detail::min_of<short>(),
                    std::multiplies<short>()),
        static_cast<short>(expected));
}

// products of the elements (the neutral element isn't 0)
template <typename T>
void test_product()
{
    std::vector<T> const v(20, T(2));
    HPX_TEST_EQ(hpx::reduce(hpx::execution::seq, v.begin(), v.end(), T(3),
                    std::multiplies<>()),
        T(3 << 20));
    HPX_TEST_EQ(hpx::reduce(hpx::execution::simd, v.begin(), v.end(), T(3),
                    std::multiplies<>()),
        T(3 << 20));
}

// a difference depends on the order
void test_order()
{
    std::vector<int> const v(100, 1);
    HPX_TEST_EQ(hpx::reduce(hpx::execution::seq, v.begin(), v.end(), 1000,
                    std::minus<>()),
        900);
}

// the operation that may not be called with packs
void test_known_not_safe()
{
    std::vector<int> const v(100, 1);
    HPX_TEST_EQ(hpx::reduce(hpx::execution::seq, v.begin(), v.end(), 0,
                    detail::add_elements()),
        100);
    HPX_TEST_EQ(hpx::reduce(hpx::execution::par, v.begin(), v.end(), 0,
                    detail::add_elements()),
        100);
}

///////////////////////////////////////////////////////////////////////////////
// The functions are called as in the scalar loop.
void test_calls()
{
    auto a = make_values<double>(103, 7);
    auto b = make_values<double>(103, 3);
    double squares = 0.0, sums = 0.0, differences = 0.0;
    for (std::size_t i = 0; i != a.size(); ++i)
    {
        squares += a[i] * a[i];
        sums += a[i] + b[i];
        differences += a[i] - b[i];
    }

    HPX_TEST_EQ(hpx::transform_reduce(hpx::execution::seq, a.begin(), a.end(),
                    0.0, std::plus<>(), move_only_square()),
        squares);
    HPX_TEST_EQ(hpx::transform_reduce(hpx::execution::seq, a.begin(), a.end(),
                    0.0, std::plus<>(), hpx::simd_safe(lvalue_square())),
        squares);

    HPX_TEST_EQ(hpx::transform_reduce(hpx::execution::seq, a.begin(), a.end(),
                    0.0, std::plus<>(), hpx::simd_safe(square_of_const())),
        squares);
    HPX_TEST_EQ(hpx::transform_reduce(hpx::execution::seq, a.begin(), a.end(),
                    0.0, hpx::simd_safe(lvalue_add()), user_square()),
        squares);
    HPX_TEST_EQ(
        hpx::transform_reduce(hpx::execution::seq, a.begin(), a.end(), 0.0,
            hpx::simd_safe(lvalue_add()), hpx::simd_safe(user_square())),
        squares);

    // one pair and all of them
    HPX_TEST_EQ(
        hpx::transform_reduce(hpx::execution::seq, a.begin(), a.begin() + 1,
            b.begin(), 0.0, std::plus<>(), hpx::simd_safe(sum_of_mutable())),
        a[0] + b[0]);
    static_assert(
        applies<seq_policy, double, std::plus<>,
            decltype(hpx::simd_safe(sum_of_mutable())), double*, double*> ==
        takes_kernel);
    HPX_TEST_EQ(
        hpx::transform_reduce(hpx::execution::seq, a.cbegin(), a.cbegin() + 1,
            b.cbegin(), 0.0, std::plus<>(), hpx::simd_safe(sum_of_mutable())),
        a[0] - b[0]);
    HPX_TEST(sums != differences);

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
    // this backend applies the function to the lanes
    double sum = 0.0;
    for (double const x : a)
    {
        sum += x;
    }
    HPX_TEST_EQ(hpx::reduce(hpx::execution::simd, a.begin(), a.end(), 0.0,
                    scalar_add()),
        sum);
#endif
}

struct terminated
{
};

bool has_terminated = false;

// An exception of a reduction called with packs terminates the program, also if
// it is thrown when the lanes of the last pack are combined. Without the kernel
// it reaches the caller. (The termination handler is replaced by one that
// throws.)
template <typename Reduce>
void test_exception(Reduce const& r)
{
    for (std::size_t const count : {lanes_of<double>, 10 * lanes_of<double>})
    {
        std::vector<double> const v(count, 1.0);
        bool caught = false;
        has_terminated = false;
        try
        {
            hpx::reduce(hpx::execution::seq, v.begin(), v.end(), 0.0,
                hpx::simd_safe(r));
        }
        catch (hpx::exception_list const&)
        {
            caught = true;
        }
        catch (terminated const&)
        {
            HPX_TEST(has_terminated);
        }
        // (the executor may put what the handler throws into a list)
        HPX_TEST_EQ(has_terminated, takes_kernel);
        HPX_TEST(caught || takes_kernel);
    }
}

void test_exceptions()
{
    hpx::parallel::detail::set_exception_list_termination_handler([] {
        has_terminated = true;
        throw terminated();
    });

    test_exception(throwing_add());
    test_exception(throwing_for_mutable());
}

///////////////////////////////////////////////////////////////////////////////
// A call of the marked functions handles a pack: a size given to them counts
// for its lanes. A run time given to them is that of an element.
template <typename Convert>
std::size_t elements_per_size(Convert const& conv)
{
    using iteration = detail::reduce_iteration<par_policy, double, std::plus<>,
        std::decay_t<Convert>>;
    auto const f =
        hpx::threads::detail::with_task_size(iteration{std::plus<>(), conv},
            detail::task_size_of_iteration<par_policy, double const&>(
                hpx::experimental::iteration_factors::memory_bound, conv,
                static_cast<double const*>(nullptr)));
    return hpx::parallel::util::detail::elements_per_task_size<par_policy,
        double const*>(f);
}

void test_elements_per_call()
{
    std::size_t const lanes = takes_kernel ? lanes_of<double> : 1;

    HPX_TEST_EQ(
        elements_per_size(hpx::nano_task(user_square{})), std::size_t(1));
    HPX_TEST_EQ(
        elements_per_size(hpx::nano_task(hpx::simd_safe(user_square{}))),
        lanes);
    HPX_TEST_EQ(
        elements_per_size(hpx::simd_safe(hpx::nano_task(user_square{}))),
        lanes);
    HPX_TEST_EQ(elements_per_size(hpx::simd_safe(user_square{})), lanes);
    HPX_TEST_EQ(elements_per_size(hpx::timed_task(hpx::simd_safe(user_square{}),
                    std::chrono::nanoseconds(5))),
        std::size_t(1));

    using zip = hpx::util::zip_iterator<double const*, double const*>;
    using binary = detail::reduce_binary_iteration<par_policy, double,
        std::plus<>, std::multiplies<>>;
    HPX_TEST_EQ((hpx::parallel::util::detail::elements_per_call<par_policy, zip,
                    binary>::call(binary{}, hpx::threads::task_size::nano)),
        lanes);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    test_type<int>();
    test_type<std::int64_t>();
    test_type<std::uint64_t>();
    test_type<float>();
    test_type<double>();

    test_vectorpack();
    test_narrow();
    test_wrapping<std::int8_t>();
    test_wrapping<std::uint8_t>();
    test_wrapping<std::int16_t>();
    test_wrapping<std::uint16_t>();
    test_product<int>();
    test_product<std::int64_t>();
    test_product<float>();
    test_product<double>();
    test_order();
    test_known_not_safe();
    test_calls();
    test_exceptions();
    test_elements_per_call();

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
