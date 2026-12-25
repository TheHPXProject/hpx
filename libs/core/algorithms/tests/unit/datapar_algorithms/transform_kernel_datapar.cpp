//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// transform runs a kernel on packs under the policies other than the
// vectorpack ones where the function is known or marked with hpx::simd_safe
// and gives the output's type for elements and for packs. Check which calls
// do, the results against std::transform, and the number of elements a call
// of the function handles. (With the emulation, these policies keep the
// element-wise loop.)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <list>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;
namespace ptraits = hpx::parallel::traits;

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using unseq_policy = hpx::execution::unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;

// how often the functions below were called with packs
std::atomic<std::size_t> pack_calls{0};

template <typename V>
void count_pack_call()
{
    if constexpr (ptraits::is_vector_pack_v<V>)
    {
        ++pack_calls;
    }
}

// Functions HPX knows nothing about, for elements and packs.
struct user_square
{
    template <typename V>
    V operator()(V const& v) const
    {
        count_pack_call<V>();
        return V(v * v);
    }
};

struct user_add
{
    template <typename V>
    V operator()(V const& a, V const& b) const
    {
        count_pack_call<V>();
        return V(a + b);
    }
};

// gives an int for std::uint8_t, a pack of std::uint8_t for packs of them
struct promoting_square
{
    template <typename V>
    auto operator()(V const& v) const
    {
        return v * v;
    }
};

// takes elements only
struct scalar_square
{
    template <typename T>
        requires(!ptraits::is_vector_pack_v<T>)
    T operator()(T const& v) const
    {
        return v * v;
    }
};

// double to float, for elements and for packs (of the lanes of the packs of
// double): only declared, for the checks of the types
struct to_float
{
    float operator()(double v) const;

    template <typename Pack>
        requires(ptraits::is_vector_pack_v<Pack>)
    auto operator()(Pack const& v) const -> ptraits::vector_pack_type_t<float,
        ptraits::vector_pack_size_v<Pack>>;
};

using marked_square = decltype(hpx::simd_safe(user_square{}));
using marked_add = decltype(hpx::simd_safe(user_add{}));

template <typename ExPolicy, typename F, typename T, typename U = T,
    typename Iter = T const*>
constexpr bool applies =
    detail::datapar_transform_applies<ExPolicy, F, U*, Iter>();

template <typename ExPolicy, typename F, typename T>
constexpr bool applies_binary =
    detail::datapar_transform_applies<ExPolicy, F, T*, T const*, T const*>();

///////////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
inline constexpr bool takes_kernel = false;
#else
inline constexpr bool takes_kernel = true;
#endif

// marked functions, also inside other wrappers
static_assert(applies<seq_policy, marked_square, double> == takes_kernel);
static_assert(applies<par_policy, marked_square, float> == takes_kernel);
static_assert(applies<seq_policy, marked_square, std::uint8_t> == takes_kernel);
static_assert(
    applies<seq_policy, decltype(hpx::nano_task(hpx::simd_safe(user_square{}))),
        double> == takes_kernel);
static_assert(
    applies<seq_policy, decltype(hpx::simd_safe(hpx::nano_task(user_square{}))),
        double> == takes_kernel);
static_assert(
    applies<seq_policy, marked_square, int, int, std::vector<int>::iterator> ==
    takes_kernel);
static_assert(applies_binary<seq_policy, marked_add, float> == takes_kernel);
static_assert(applies_binary<par_policy, marked_add, int> == takes_kernel);

// the operations HPX knows, without a mark
static_assert(applies<seq_policy, std::negate<>, int> == takes_kernel);
static_assert(applies<par_policy, std::negate<int>, int> == takes_kernel);
static_assert(applies<seq_policy, std::bit_not<>, unsigned> == takes_kernel);
static_assert(applies<seq_policy, hpx::identity, int> == takes_kernel);
static_assert(applies_binary<seq_policy, std::plus<>, int> == takes_kernel);
static_assert(applies_binary<par_policy, std::multiplies<double>, double> ==
    takes_kernel);

// another output type, with the lanes of the input's packs, where the backend
// has packs of float with the lanes of the packs of double (SVE's packs have
// the length of the hardware's vectors, the packs of float twice the lanes)
inline constexpr std::size_t double_lanes =
    ptraits::vector_pack_size_v<ptraits::vector_pack_type_t<double, 0>>;
inline constexpr bool to_float_takes_kernel = takes_kernel &&
    ptraits::vector_pack_size_v<
        ptraits::vector_pack_type_t<float, double_lanes>> == double_lanes;

static_assert(
    applies<seq_policy, decltype(hpx::simd_safe(to_float{})), double, float> ==
    to_float_takes_kernel);

// not marked, or not for packs
static_assert(!applies<seq_policy, user_square, double>);
static_assert(!applies_binary<seq_policy, user_add, double>);
static_assert(!applies<seq_policy, std::negate<long long>, int>);

// another type for elements than for packs, or than the output's
static_assert(!applies<seq_policy, decltype(hpx::simd_safe(promoting_square{})),
    std::uint8_t>);
static_assert(!applies<seq_policy, marked_square, int, long long>);

// other ranges and policies
static_assert(!applies<seq_policy, marked_square, int, int,
    std::list<int>::const_iterator>);
static_assert(!applies<seq_policy, marked_square, bool>);
static_assert(!applies<seq_policy, hpx::identity, std::string>);
static_assert(!applies<simd_policy, marked_square, double>);
static_assert(!applies<unseq_policy, marked_square, double>);
static_assert(!applies<seq_policy, marked_square, int const, int const>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T, 0>>;

// small values: the squares are exact for the floating point types
template <typename T>
std::vector<T> make_values(std::size_t const size, std::size_t const step)
{
    std::vector<T> values(size);
    std::size_t i = 0;
    std::ranges::generate(
        values, [&] { return static_cast<T>((i++ * step) % 23); });
    return values;
}

template <typename ExPolicy, typename T>
void test_range(ExPolicy const& policy, T const* first, T const* second,
    std::size_t const count)
{
    std::vector<T> expected(count + 1, T(99));
    std::vector<T> result(count + 1, T(99));

    std::transform(first, first + count, expected.begin(), user_square{});
    auto const r = hpx::transform(policy, first, first + count, result.begin(),
        hpx::simd_safe(user_square{}));
    HPX_TEST(r == result.begin() + count);
    HPX_TEST(result == expected);

    std::transform(first, first + count, expected.begin(), std::negate<T>{});
    hpx::transform(
        policy, first, first + count, result.begin(), std::negate<T>{});
    HPX_TEST(result == expected);

    std::transform(first, first + count, second, expected.begin(), user_add{});
    auto const r2 = hpx::transform(policy, first, first + count, second,
        result.begin(), hpx::simd_safe(user_add{}));
    HPX_TEST(r2 == result.begin() + count);
    HPX_TEST(result == expected);

    std::transform(
        first, first + count, second, expected.begin(), std::multiplies<T>{});
    hpx::transform(policy, first, first + count, second, result.begin(),
        std::multiplies<T>{});
    HPX_TEST(result == expected);

    // the second range shorter than the first
    std::size_t const shorter = count / 2;
    std::ranges::fill(expected, T(99));
    std::ranges::fill(result, T(99));
    std::transform(
        first, first + shorter, second, expected.begin(), user_add{});
    auto const r3 = hpx::ranges::transform(policy, first, first + count, second,
        second + shorter, result.begin(), hpx::simd_safe(user_add{}));
    HPX_TEST(r3.in1 == first + shorter);
    HPX_TEST(r3.in2 == second + shorter);
    HPX_TEST(r3.out == result.begin() + shorter);
    HPX_TEST(result == expected);
}

template <typename T>
void test_type()
{
    std::size_t const max_count = 10 * lanes_of<T> + 3;
    auto const a = make_values<T>(max_count + 3, 7);
    auto const b = make_values<T>(max_count + 3, 5);

    // every size up to ten packs, with the first element at different
    // positions in a pack
    for (std::size_t offset = 0; offset != 3; ++offset)
    {
        for (std::size_t count = 0; count <= max_count; ++count)
        {
            test_range(hpx::execution::seq, a.data() + offset,
                b.data() + offset, count);
        }
    }
    for (std::size_t const count : {std::size_t(1000), std::size_t(100003)})
    {
        auto const c = make_values<T>(count, 7);
        auto const d = make_values<T>(count, 5);
        test_range(hpx::execution::seq, c.data(), d.data(), count);
        test_range(hpx::execution::par, c.data(), d.data(), count);
    }

    // in place, and without a policy
    auto expected = a;
    std::ranges::transform(expected, expected.begin(), user_square{});
    auto result = a;
    hpx::transform(hpx::execution::par, result.begin(), result.end(),
        result.begin(), hpx::simd_safe(user_square{}));
    HPX_TEST(result == expected);

    result = a;
    hpx::transform(result.begin(), result.end(), result.begin(),
        hpx::simd_safe(user_square{}));
    HPX_TEST(result == expected);

    result = a;
    hpx::ranges::transform(
        result, result.begin(), hpx::simd_safe(user_square{}));
    HPX_TEST(result == expected);
}

// the kernel calls the marked functions with packs, the scalar loop doesn't
void test_calls()
{
    auto const a = make_values<double>(1003, 7);
    std::vector<double> result(a.size());

    pack_calls = 0;
    hpx::transform(hpx::execution::seq, a.begin(), a.end(), result.begin(),
        hpx::simd_safe(user_square{}));
    HPX_TEST_EQ(pack_calls != 0, takes_kernel);

    // (the projection of the unary transform is passed on as an lvalue)
    pack_calls = 0;
    hpx::transform(hpx::execution::par, a.begin(), a.end(), result.begin(),
        hpx::simd_safe(user_square{}));
    HPX_TEST_EQ(pack_calls != 0, takes_kernel);

    pack_calls = 0;
    hpx::transform(hpx::execution::par, a.begin(), a.end(), a.begin(),
        result.begin(), hpx::simd_safe(user_add{}));
    HPX_TEST_EQ(pack_calls != 0, takes_kernel);

    pack_calls = 0;
    hpx::transform(
        hpx::execution::seq, a.begin(), a.end(), result.begin(), user_square{});
    HPX_TEST_EQ(pack_calls.load(), std::size_t(0));

    // projections keep the scalar loop
    pack_calls = 0;
    hpx::ranges::transform(hpx::execution::seq, a, result.begin(),
        hpx::simd_safe(user_square{}), [](double v) { return v; });
    HPX_TEST_EQ(pack_calls.load(), std::size_t(0));

    // a function for elements only, other types and ranges
    hpx::transform(hpx::execution::seq, a.begin(), a.end(), result.begin(),
        scalar_square{});
    HPX_TEST_EQ(result[5], a[5] * a[5]);

    std::vector<std::uint8_t> const bytes(301, std::uint8_t(17));
    std::vector<std::uint8_t> squares(bytes.size());
    hpx::transform(hpx::execution::seq, bytes.begin(), bytes.end(),
        squares.begin(), hpx::simd_safe(promoting_square{}));
    HPX_TEST_EQ(squares[300], static_cast<std::uint8_t>(17 * 17));
    hpx::transform(hpx::execution::seq, bytes.begin(), bytes.end(),
        squares.begin(), hpx::simd_safe(user_square{}));
    HPX_TEST_EQ(squares[300], static_cast<std::uint8_t>(17 * 17));

    std::list<double> const list(a.begin(), a.end());
    hpx::transform(hpx::execution::seq, list.begin(), list.end(),
        result.begin(), hpx::simd_safe(user_square{}));
    HPX_TEST_EQ(result[7], a[7] * a[7]);
}

///////////////////////////////////////////////////////////////////////////////
// A call of the marked functions handles a pack: a size given to them counts
// for its lanes. A run time given to them is that of an element.
template <typename F>
std::size_t elements_per_size(F const& f, hpx::threads::task_size const size)
{
    using zip = hpx::util::zip_iterator<double const*, double*>;
    using iteration = detail::transform_iteration<par_policy, F, hpx::identity>;
    return hpx::parallel::util::detail::elements_per_call<par_policy, zip,
        iteration>::call(iteration{f, hpx::identity{}}, size);
}

void test_elements_per_call()
{
    std::size_t const lanes = takes_kernel ? lanes_of<double> : 1;
    auto const nano = hpx::threads::task_size::nano;

    HPX_TEST_EQ(elements_per_size(user_square{}, nano), std::size_t(1));
    HPX_TEST_EQ(elements_per_size(hpx::simd_safe(user_square{}), nano), lanes);
    HPX_TEST_EQ(
        elements_per_size(hpx::nano_task(hpx::simd_safe(user_square{})), nano),
        lanes);

    // the lanes of the packs of the input, also where those of the output
    // differ (the packs of float have twice as many), where the kernel runs
    using zip_to_float = hpx::util::zip_iterator<double const*, float*>;
    using to_float_iteration = detail::transform_iteration<par_policy,
        decltype(hpx::simd_safe(to_float{})), hpx::identity>;
    HPX_TEST_EQ((hpx::parallel::util::detail::elements_per_call<par_policy,
                    zip_to_float, to_float_iteration>::
                        call(to_float_iteration{hpx::simd_safe(to_float{}),
                                 hpx::identity{}},
                            nano)),
        to_float_takes_kernel ? lanes : std::size_t(1));

    using zip = hpx::util::zip_iterator<double const*, double const*, double*>;
    using binary = detail::transform_binary_iteration<par_policy, marked_add,
        hpx::identity, hpx::identity>;
    HPX_TEST_EQ((hpx::parallel::util::detail::elements_per_call<par_policy, zip,
                    binary>::call(binary{hpx::simd_safe(user_add{}),
                                      hpx::identity{}, hpx::identity{}},
                    nano)),
        lanes);
}

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////
// known operations on narrow integers into an output of their type: they give
// an int for elements, the store wraps it to T as the lanes do (the reference
// computes in long long and wraps each value)
template <typename T>
void test_wrapping()
{
    static_assert(applies_binary<seq_policy, std::plus<>, T> == takes_kernel);
    static_assert(applies_binary<par_policy, std::minus<>, T> == takes_kernel);
    static_assert(
        applies_binary<seq_policy, std::multiplies<>, T> == takes_kernel);
    static_assert(
        applies_binary<seq_policy, std::bit_xor<>, T> == takes_kernel);
    static_assert(applies<seq_policy, detail::square, T> == takes_kernel);
    static_assert(applies<seq_policy, std::negate<>, T> == takes_kernel);
    static_assert(applies<seq_policy, std::bit_not<>, T> == takes_kernel);

    // a wider output needs the wide values, division doesn't wrap
    static_assert(!applies<seq_policy, detail::square, T, int>);
    static_assert(!applies_binary<seq_policy, std::divides<>, T>);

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

    for (std::size_t const size : {std::size_t(1), std::size_t(37),
             std::size_t(1003), std::size_t(100003)})
    {
        std::vector<T> a(size), b(size), result(size), expected(size);
        for (std::size_t i = 0; i != size; ++i)
        {
            a[i] = static_cast<T>(dist(gen));
            b[i] = static_cast<T>(dist(gen));
        }

        auto const check_binary = [&](auto const& policy, auto op,
                                      auto reference) {
            for (std::size_t i = 0; i != size; ++i)
            {
                expected[i] =
                    static_cast<T>(reference(static_cast<long long>(a[i]),
                        static_cast<long long>(b[i])));
            }
            hpx::transform(
                policy, a.begin(), a.end(), b.begin(), result.begin(), op);
            HPX_TEST(result == expected);
        };
        auto const check_unary = [&](auto const& policy, auto op,
                                     auto reference) {
            for (std::size_t i = 0; i != size; ++i)
            {
                expected[i] =
                    static_cast<T>(reference(static_cast<long long>(a[i])));
            }
            hpx::transform(policy, a.begin(), a.end(), result.begin(), op);
            HPX_TEST(result == expected);
        };
        auto const check_wrapping = [&](auto const& policy) {
            check_binary(policy, std::plus<>(),
                [](long long x, long long y) { return x + y; });
            check_binary(policy, std::minus<>(),
                [](long long x, long long y) { return x - y; });
            check_binary(policy, std::multiplies<>(),
                [](long long x, long long y) { return x * y; });
            check_binary(policy, std::bit_xor<>(),
                [](long long x, long long y) { return x ^ y; });
            check_unary(
                policy, detail::square(), [](long long x) { return x * x; });
            check_unary(
                policy, std::negate<>(), [](long long x) { return -x; });
            check_unary(
                policy, std::bit_not<>(), [](long long x) { return ~x; });

            // in place
            std::vector<T> c = a;
            hpx::transform(policy, c.begin(), c.end(), b.begin(), c.begin(),
                std::multiplies<>());
            for (std::size_t i = 0; i != size; ++i)
            {
                expected[i] = static_cast<T>(static_cast<long long>(a[i]) *
                    static_cast<long long>(b[i]));
            }
            HPX_TEST(c == expected);
        };
        check_wrapping(hpx::execution::seq);
        check_wrapping(hpx::execution::par);
    }
}

int hpx_main()
{
    test_type<int>();
    test_type<std::int64_t>();
    test_type<std::uint64_t>();
    test_type<float>();
    test_type<double>();

    test_wrapping<std::int8_t>();
    test_wrapping<std::uint8_t>();
    test_wrapping<std::int16_t>();
    test_wrapping<std::uint16_t>();
    test_calls();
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
