//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The scans (inclusive_scan, exclusive_scan, transform_inclusive_scan,
// transform_exclusive_scan) run the datapar kernel where datapar_scan_applies
// accepts the call: for integers and the known operations with every policy
// that takes the kernel, for floating point and conversions that take packs
// with the vectorpack policies only. Step 3 of the parallel scans runs a pack
// loop where datapar_scan_update_applies accepts the call. Check which calls
// do, and the results against the std:: scans for all counts up to a few
// packs, at every offset into a pack, in place, and for large ranges.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <iterator>
#include <numeric>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T, typename Op = std::plus<>,
    typename Conv = hpx::identity, typename Init = T,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool kernel =
    detail::datapar_scan_applies<ExPolicy, Iter, Iter, Init, Op, Conv>();

template <typename ExPolicy, typename T, typename Op = std::plus<>,
    typename Val = T, typename Iter = typename std::vector<T>::iterator>
constexpr bool update_kernel =
    detail::datapar_scan_update_applies<ExPolicy, Iter, Val, Op>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

// a conversion that takes and returns packs (and elements)
struct twice
{
    template <typename T>
    T operator()(T const& x) const
    {
        return T(x + x);
    }
};

// a conversion that takes elements only (its results go into the lanes of a
// pack, one by one)
struct add_three
{
    template <typename T>
        requires(std::is_arithmetic_v<T>)
    T operator()(T x) const
    {
        return T(x + 3);
    }
};

// a conversion to a wider type, called with each element
struct widen
{
    std::int64_t operator()(int x) const
    {
        return std::int64_t(x) * 1000000;
    }
};

// an operation the kernel doesn't know
struct my_plus
{
    template <typename T>
    T operator()(T const& a, T const& b) const
    {
        return a + b;
    }
};

// a wrapper of a function object (see hpx::traits::wrapped_function_traits),
// as other libraries wrap the operations they are given: the kernel knows
// the operation it wraps
template <typename F>
struct wrapped
{
    using wrapped_function_type = F;

    F const& wrapped_function() const noexcept
    {
        return f;
    }

    template <typename T>
    T operator()(T const& a, T const& b) const
    {
        return f(a, b);
    }

    F f;
};

// an operation that declares itself as addition (see
// hpx::traits::binary_operation_of)
struct my_add
{
    template <typename T>
    T operator()(T const& a, T const& b) const
    {
        return a + b;
    }
};

template <typename T>
struct hpx::traits::binary_operation_of<my_add, T>
  : std::integral_constant<hpx::traits::binary_operation,
        hpx::traits::binary_operation::plus>
{
};

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
inline constexpr bool takes_kernel = false;

// the emulation runs each pack operation as a loop over the lanes, slower
// than the scalar loop
static_assert(!kernel<seq_policy, int>);
static_assert(!kernel<par_policy, std::int64_t>);
static_assert(!update_kernel<par_policy, int>);
#elif defined(HPX_HAVE_DATAPAR)
// all other backends have fast pack operations
inline constexpr bool takes_kernel = true;

// integers only in packs of at least 4 lanes (int64_t takes 2 lanes with
// SSE2 and NEON)
inline constexpr bool int64_kernel =
    hpx::parallel::traits::vector_pack_size_v<
        hpx::parallel::traits::vector_pack_type_t<std::int64_t, 0>> >= 4;

static_assert(kernel<seq_policy, int>);
static_assert(kernel<par_policy, std::int64_t> == int64_kernel);
static_assert(kernel<simd_policy, std::int64_t> == int64_kernel);
static_assert(kernel<par_unseq_policy, std::uint8_t>);
static_assert(kernel<seq_policy, int, std::plus<int>>);
static_assert(kernel<seq_policy, int, std::bit_xor<>>);
static_assert(kernel<seq_policy, std::uint16_t, std::bit_and<std::uint16_t>>);
static_assert(kernel<seq_policy, int, std::bit_or<>, hpx::identity, int, int*>);
static_assert(kernel<seq_policy, int, wrapped<std::plus<int>>>);
static_assert(kernel<par_policy, std::uint8_t, wrapped<std::bit_xor<>>>);
static_assert(kernel<seq_policy, int, my_add>);
static_assert(update_kernel<par_policy, int, wrapped<std::plus<>>>);
static_assert(update_kernel<par_policy, int, my_add>);

// HPX's wrappers (a task size, a run time) show the operation they wrap
static_assert(kernel<seq_policy, int, decltype(hpx::nano_task(std::plus<>{}))>);
static_assert(
    update_kernel<par_policy, int, decltype(hpx::nano_task(std::plus<>{}))>);

// conversions marked with hpx::simd_safe are called with packs by the other
// policies too
static_assert(detail::datapar_scan_conversion<par_policy,
                  std::vector<int>::iterator, std::vector<int>::iterator, int,
                  std::plus<>, decltype(hpx::simd_safe(twice{}))>() ==
    detail::datapar_scan_conversion_kind::packs);

// conversions with integer results with the other policies too, called with
// each element (never with packs), from ranges of other types as well
static_assert(kernel<seq_policy, int, std::plus<>, twice>);
static_assert(kernel<par_policy, std::uint8_t, std::bit_xor<>, add_three>);
static_assert(
    detail::datapar_scan_conversion<par_policy, std::vector<int>::iterator,
        std::vector<int>::iterator, int, std::plus<>, twice>() ==
    detail::datapar_scan_conversion_kind::elements);
static_assert(
    detail::datapar_scan_applies<par_policy, std::vector<int>::iterator,
        std::vector<std::int64_t>::iterator, std::int64_t, std::plus<>,
        widen>() == int64_kernel);
static_assert(
    detail::datapar_scan_applies<seq_policy, std::deque<int>::iterator,
        std::vector<std::int64_t>::iterator, std::int64_t, std::plus<>,
        widen>() == int64_kernel);

// step 3 combines each element once: floating point too
static_assert(update_kernel<par_policy, int>);
static_assert(update_kernel<par_policy, double>);
#else
inline constexpr bool takes_kernel = false;
#endif

// floating point (the kernel combines in another order, which changes the
// rounding) and conversions only with the vectorpack policies
static_assert(!kernel<seq_policy, double>);
static_assert(!kernel<par_policy, float>);
static_assert(!kernel<seq_policy, double, std::plus<>, twice>);
static_assert(kernel<simd_policy, double>);
static_assert(kernel<par_simd_policy, float>);
static_assert(kernel<simd_policy, int, std::plus<>, twice>);
static_assert(kernel<par_simd_policy, double, std::plus<>, twice>);
static_assert(
    detail::datapar_scan_conversion<simd_policy, std::vector<int>::iterator,
        std::vector<int>::iterator, int, std::plus<>, twice>() ==
    detail::datapar_scan_conversion_kind::packs);

// conversions that don't take packs are called with each element by the
// vectorpack policies, floating point included
static_assert(kernel<simd_policy, float, std::plus<>, add_three>);
static_assert(detail::datapar_scan_conversion<par_simd_policy,
                  std::vector<double>::iterator, std::vector<double>::iterator,
                  double, std::plus<>, add_three>() ==
    detail::datapar_scan_conversion_kind::elements);
static_assert(update_kernel<simd_policy, double>);

// not for operations the kernel doesn't know or computes in another type,
// for bitwise operations on floating point, for an initial value of another
// type, for value types the backends don't put into packs, for ranges that
// aren't contiguous, for volatile elements
static_assert(!kernel<simd_policy, int, my_plus>);
static_assert(!kernel<simd_policy, int, wrapped<my_plus>>);
static_assert(!kernel<simd_policy, int, wrapped<std::plus<long long>>>);
static_assert(!kernel<simd_policy, int, std::plus<long long>>);
static_assert(!kernel<simd_policy, int, std::multiplies<>>);
static_assert(!kernel<simd_policy, float, std::bit_xor<>>);
static_assert(
    !kernel<simd_policy, std::int64_t, std::plus<>, hpx::identity, int>);
static_assert(!kernel<simd_policy, bool>);
static_assert(!kernel<simd_policy, long double>);
static_assert(!kernel<simd_policy, int, std::plus<>, hpx::identity, int,
    std::deque<int>::iterator>);
static_assert(
    !kernel<simd_policy, int, std::plus<>, hpx::identity, int, int volatile*>);
static_assert(!kernel<par_policy, float, std::plus<>, add_three>);
static_assert(
    !detail::datapar_scan_applies<simd_policy, std::vector<int>::iterator,
        std::vector<int>::iterator, int, std::plus<>, widen>());
static_assert(!update_kernel<simd_policy, int, my_plus>);
static_assert(!update_kernel<simd_policy, std::int64_t, std::plus<>, int>);
static_assert(!update_kernel<simd_policy, int, std::plus<>, int,
    std::deque<int>::iterator>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T, 0>>;

// values whose sums wrap for the small and the unsigned integers (they are
// computed in int or wrap modulo 2^n), small values for the wider signed
// integers (no overflow) and floating point (exact sums)
template <typename T>
std::vector<T> make_values(std::size_t size)
{
    std::vector<T> v(size);
    std::generate(v.begin(), v.end(), [i = std::size_t(0)]() mutable {
        std::size_t const index = i++;
        if constexpr (std::is_unsigned_v<T> || sizeof(T) < sizeof(int))
        {
            return static_cast<T>(index * 37 + 11);
        }
        else
        {
            return T(static_cast<int>(index % 7) - 3);
        }
    });
    return v;
}

template <typename T>
constexpr T init_value() noexcept
{
    return T(5);
}

// The four scans of the range [first, first + count) of the values into a
// range of the same size (and in place), with and without an initial value,
// against the std:: scans.
template <typename ExPolicy, typename T, typename Op, typename Conv>
void test_scans(ExPolicy&& policy, std::vector<T> const& values,
    std::size_t offset, std::size_t count, Op op, Conv conv)
{
    auto const first = values.begin() + static_cast<std::ptrdiff_t>(offset);
    auto const last = first + static_cast<std::ptrdiff_t>(count);
    T const init = init_value<T>();

    std::vector<T> converted(first, last);
    std::transform(converted.begin(), converted.end(), converted.begin(), conv);

    // inclusive_scan with and without init, its range form
    {
        std::vector<T> expected(count), d(count), r(count);
        std::inclusive_scan(first, last, expected.begin(), op, init);
        HPX_TEST(hpx::inclusive_scan(
                     policy, first, last, d.begin(), op, init) == d.end());
        HPX_TEST(d == expected);
        hpx::ranges::inclusive_scan(policy, first, last, r.begin(), op, init);
        HPX_TEST(r == expected);

        std::inclusive_scan(first, last, expected.begin(), op);
        HPX_TEST(
            hpx::inclusive_scan(policy, first, last, d.begin(), op) == d.end());
        HPX_TEST(d == expected);

        // in place
        std::vector<T> p(first, last);
        std::inclusive_scan(first, last, expected.begin(), op, init);
        hpx::inclusive_scan(policy, p.begin(), p.end(), p.begin(), op, init);
        HPX_TEST(p == expected);
    }

    // exclusive_scan, its range form
    {
        std::vector<T> expected(count), d(count), r(count);
        std::exclusive_scan(first, last, expected.begin(), init, op);
        HPX_TEST(hpx::exclusive_scan(
                     policy, first, last, d.begin(), init, op) == d.end());
        HPX_TEST(d == expected);
        hpx::ranges::exclusive_scan(policy, first, last, r.begin(), init, op);
        HPX_TEST(r == expected);

        // in place
        std::vector<T> p(first, last);
        hpx::exclusive_scan(policy, p.begin(), p.end(), p.begin(), init, op);
        HPX_TEST(p == expected);
    }

    // transform_inclusive_scan with and without init
    {
        std::vector<T> expected(count), d(count);
        std::inclusive_scan(
            converted.begin(), converted.end(), expected.begin(), op, init);
        HPX_TEST(hpx::transform_inclusive_scan(policy, first, last, d.begin(),
                     op, conv, init) == d.end());
        HPX_TEST(d == expected);

        std::inclusive_scan(
            converted.begin(), converted.end(), expected.begin(), op);
        HPX_TEST(hpx::transform_inclusive_scan(
                     policy, first, last, d.begin(), op, conv) == d.end());
        HPX_TEST(d == expected);
    }

    // transform_exclusive_scan, in place
    {
        std::vector<T> expected(count), d(count);
        std::exclusive_scan(
            converted.begin(), converted.end(), expected.begin(), init, op);
        HPX_TEST(hpx::transform_exclusive_scan(policy, first, last, d.begin(),
                     init, op, conv) == d.end());
        HPX_TEST(d == expected);

        std::vector<T> p(first, last);
        hpx::transform_exclusive_scan(
            policy, p.begin(), p.end(), p.begin(), init, op, conv);
        HPX_TEST(p == expected);
    }
}

// all counts up to a few packs, at every offset into a pack
template <typename ExPolicy, typename T, typename Op, typename Conv>
void test_positions(ExPolicy&& policy, Op op, Conv conv)
{
    constexpr std::size_t lanes = lanes_of<T>;
    std::size_t const max_count = 4 * lanes + 3;
    std::vector<T> const values = make_values<T>(max_count + lanes);

    for (std::size_t offset = 0; offset != lanes; ++offset)
    {
        for (std::size_t count = 0; count <= max_count; ++count)
        {
            test_scans(policy, values, offset, count, op, conv);
        }
    }
}

// large ranges, with partitioning
template <typename ExPolicy, typename T, typename Op, typename Conv>
void test_large(ExPolicy&& policy, Op op, Conv conv)
{
    for (std::size_t size : {std::size_t(1000), std::size_t(100003)})
    {
        std::vector<T> const values = make_values<T>(size);
        test_scans(policy, values, 0, size, op, conv);
    }
}

// the transform scans of a range of int into int64_t with widen, called
// with each element, against the std:: scans
template <typename ExPolicy>
void test_widening(ExPolicy&& policy)
{
    std::size_t const lanes = lanes_of<std::int64_t>;
    for (std::size_t count : {std::size_t(0), std::size_t(1), lanes - 1, lanes,
             3 * lanes + 1, std::size_t(1000), std::size_t(100003)})
    {
        std::vector<int> const values = make_values<int>(count);
        std::int64_t const init = 7;

        std::vector<std::int64_t> expected(count), d(count);
        std::transform_inclusive_scan(values.begin(), values.end(),
            expected.begin(), std::plus<>{}, widen{}, init);
        HPX_TEST(
            hpx::transform_inclusive_scan(policy, values.begin(), values.end(),
                d.begin(), std::plus<>{}, widen{}, init) == d.end());
        HPX_TEST(d == expected);

        std::transform_exclusive_scan(values.begin(), values.end(),
            expected.begin(), init, std::plus<>{}, widen{});
        HPX_TEST(
            hpx::transform_exclusive_scan(policy, values.begin(), values.end(),
                d.begin(), init, std::plus<>{}, widen{}) == d.end());
        HPX_TEST(d == expected);
    }
}

template <typename T, typename Op, typename Conv = hpx::identity>
void test_type(Op op, Conv conv = Conv{})
{
    using namespace hpx::execution;

    if constexpr (std::is_integral_v<T>)
    {
        test_positions<sequenced_policy const&, T>(seq, op, conv);
        test_positions<parallel_policy const&, T>(par, op, conv);
        test_positions<parallel_unsequenced_policy const&, T>(
            par_unseq, op, conv);

        test_large<parallel_policy const&, T>(par, op, conv);
        test_large<parallel_unsequenced_policy const&, T>(par_unseq, op, conv);
    }

    test_positions<simd_policy const&, T>(simd, op, conv);
    test_positions<par_simd_policy const&, T>(par_simd, op, conv);
    test_large<par_simd_policy const&, T>(par_simd, op, conv);
}

// a generic conversion whose body doesn't compile for packs: the policies
// that may not call it with packs never ask whether it takes them
inline constexpr auto unconstrained_add_three = [](auto x) {
    return static_cast<int>(x) + 3;
};

static_assert(
    detail::datapar_scan_conversion<seq_policy, std::vector<int>::iterator,
        std::vector<int>::iterator, int, std::plus<>,
        std::decay_t<decltype(unconstrained_add_three)>>() ==
    (takes_kernel ? detail::datapar_scan_conversion_kind::elements :
                    detail::datapar_scan_conversion_kind::none));

void test_unconstrained_conversion()
{
    std::vector<int> const values = make_values<int>(1000);
    std::vector<int> expected(values.size()), d(values.size());
    std::transform_inclusive_scan(values.begin(), values.end(),
        expected.begin(), std::plus<>{}, unconstrained_add_three);
    hpx::transform_inclusive_scan(hpx::execution::seq, values.begin(),
        values.end(), d.begin(), std::plus<>{}, unconstrained_add_three);
    HPX_TEST(d == expected);
    hpx::transform_inclusive_scan(hpx::execution::par, values.begin(),
        values.end(), d.begin(), std::plus<>{}, unconstrained_add_three);
    HPX_TEST(d == expected);
}

int hpx_main()
{
    test_unconstrained_conversion();

    test_type<std::int8_t>(std::plus<std::int8_t>{});
    test_type<std::uint16_t>(std::plus<std::uint16_t>{});
    test_type<int>(std::plus<>{});
    test_type<std::int64_t>(std::plus<>{});

    test_type<std::uint8_t>(std::bit_xor<std::uint8_t>{});
    test_type<int>(std::bit_or<int>{});
    test_type<std::uint32_t>(std::bit_and<>{});

    // floating point and conversions that take packs with the vectorpack
    // policies (integer values, their sums are exact)
    test_type<float>(std::plus<>{});
    test_type<double>(std::plus<double>{});
    test_type<int>(std::plus<>{}, twice{});
    test_type<double>(std::plus<>{}, twice{});

    // marked conversions with packs, and operations with a task size
    test_type<int>(std::plus<>{}, hpx::simd_safe(twice{}));
    test_type<std::int64_t>(hpx::nano_task(std::plus<>{}));

    // conversions that take elements only: with each policy for integers,
    // with the vectorpack policies for floating point; and from a range of
    // another type
    test_type<std::uint8_t>(std::bit_xor<std::uint8_t>{}, add_three{});
    test_type<int>(std::plus<>{}, add_three{});
    test_type<std::int64_t>(std::plus<>{}, add_three{});
    test_type<float>(std::plus<>{}, add_three{});
    test_widening(hpx::execution::seq);
    test_widening(hpx::execution::par);
    test_widening(hpx::execution::par_simd);

    // wrapped operations and operations that declare what they compute,
    // as the operations themselves
    test_type<int>(wrapped<std::plus<int>>{});
    test_type<std::uint8_t>(wrapped<std::bit_xor<>>{});
    test_type<std::int64_t>(my_add{});
    test_type<double>(wrapped<std::plus<>>{});

    // operations the kernel doesn't know keep the scalar loop
    test_type<int>(my_plus{});
    test_type<std::uint32_t>(std::multiplies<>{});

    HPX_TEST((takes_kernel == kernel<seq_policy, int>) );

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
