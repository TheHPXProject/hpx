//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// adjacent_difference called with the policies other than the vectorpack
// ones runs the datapar kernel with to_simd(policy) where the result can't
// differ from the element-wise loop (datapar_adjacent_difference_applies),
// also for the parts of the parallel algorithm. Check which calls do, and
// the results against the element-wise loop, bit for bit: floating point
// values with -0.0, NaN, infinities and subnormals, integers that wrap
// around. Also check the overlapping (in-place) calls the sequential
// algorithm allows, which keep the element-wise loop. (With the emulation,
// these policies keep the element-wise loop.)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <random>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T, typename Op = std::minus<>,
    typename Out = T, typename InIter = typename std::vector<T>::iterator,
    typename OutIter = typename std::vector<Out>::iterator>
constexpr bool kernel = detail::datapar_adjacent_difference_applies<ExPolicy,
    InIter, OutIter, Op>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(kernel<seq_policy, int>);
static_assert(kernel<par_policy, double>);
static_assert(kernel<par_unseq_policy, std::uint8_t>);
static_assert(kernel<seq_policy, std::int8_t, std::minus<std::int8_t>>);
static_assert(kernel<seq_policy, float, std::minus<float>>);
static_assert(kernel<seq_policy, int, hpx::parallel::detail::minus>);
static_assert(kernel<seq_policy, int, std::minus<>, int, int const*, int*>);
static_assert(
    kernel<std::decay_t<decltype(hpx::execution::par(hpx::execution::task))>,
        std::int64_t>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the element-wise loop
static_assert(!kernel<seq_policy, int>);
static_assert(!kernel<par_policy, double>);
#endif

// the vectorpack policies always take the kernel where the iterator allows
static_assert(!kernel<simd_policy, int>);
static_assert(!kernel<par_simd_policy, int>);

// not for value types the backends don't put into packs, operations other
// than subtraction, typed subtractions of other types (they convert the
// elements), destinations of other value types, ranges that aren't
// contiguous and volatile elements
inline constexpr auto minus_lambda = [](int a, int b) { return a - b; };

static_assert(!kernel<seq_policy, bool>);
static_assert(!kernel<seq_policy, long double>);
static_assert(!kernel<seq_policy, int, std::plus<>>);
static_assert(!kernel<seq_policy, int, std::minus<long long>>);
static_assert(!kernel<seq_policy, float, std::minus<double>>);
static_assert(!kernel<seq_policy, int, std::decay_t<decltype(minus_lambda)>>);
static_assert(!kernel<seq_policy, int, std::minus<>, long long>);
static_assert(
    !kernel<seq_policy, int, std::minus<>, int, std::deque<int>::iterator>);
static_assert(!kernel<seq_policy, int, std::minus<>, int,
    std::vector<int>::iterator, std::deque<int>::iterator>);
static_assert(!kernel<seq_policy, int, std::minus<>, int, int volatile*>);
static_assert(!kernel<seq_policy, int, std::minus<>, int,
    std::vector<int>::iterator, int volatile*>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T, 0>>;

// The same bytes (-0.0 and 0.0 compare equal, NaN to nothing).
template <typename T>
bool same_bytes(T const* a, T const* b, std::size_t count)
{
    return count == 0 || std::memcmp(a, b, count * sizeof(T)) == 0;
}

template <typename T>
bool same_bytes(std::vector<T> const& a, std::vector<T> const& b)
{
    return a.size() == b.size() && same_bytes(a.data(), b.data(), a.size());
}

// random values, for floating point with the special values, for integers
// over the whole range (the differences wrap around)
template <typename T>
std::vector<T> make_values(std::size_t size, unsigned seed)
{
    std::mt19937 gen(seed);
    std::vector<T> v(size);
    if constexpr (std::is_floating_point_v<T>)
    {
        using limits = std::numeric_limits<T>;
        T const specials[] = {T(-0.0), T(0.0), limits::quiet_NaN(),
            limits::infinity(), -limits::infinity(), limits::denorm_min(),
            -limits::denorm_min(), (limits::min) (), (limits::max) (),
            limits::lowest(), limits::epsilon()};
        std::uniform_int_distribution<int> pick(0, 15);
        std::uniform_real_distribution<T> real(T(-1000), T(1000));
        for (auto& e : v)
        {
            int const k = pick(gen);
            e = k < 11 ? specials[k] : real(gen);
        }
    }
    else
    {
        // (the difference of signed values as wide as int or wider must not
        // overflow)
        constexpr bool halve = std::is_signed_v<T> && sizeof(T) >= sizeof(int);
        std::uniform_int_distribution<std::int64_t> dist(
            static_cast<std::int64_t>((std::numeric_limits<T>::min)()) /
                (halve ? 2 : 1),
            static_cast<std::int64_t>((std::numeric_limits<T>::max)()) /
                (halve ? 2 : 1));
        for (auto& e : v)
        {
            e = static_cast<T>(dist(gen));
        }
    }
    return v;
}

// the element-wise adjacent_difference of in[first, last) to out[first, ...)
template <typename T>
void adjacent_difference_elementwise(std::vector<T> const& in,
    std::vector<T>& out, std::size_t first, std::size_t last)
{
    if (first == last)
    {
        return;
    }
    out[first] = in[first];
    for (std::size_t i = first + 1; i != last; ++i)
    {
        out[i] = static_cast<T>(in[i] - in[i - 1]);
    }
}

// all counts up to a few packs, at every offset into a pack (input and
// output at the same offset, and at offsets that differ), the elements
// around the result unchanged
template <typename ExPolicy, typename T, typename Op>
void test_positions(ExPolicy&& policy, std::vector<T> const& init, Op op)
{
    constexpr std::size_t lanes = lanes_of<T>;
    std::size_t const max_count = 4 * lanes + 3;
    HPX_TEST(init.size() >= max_count + 2 * lanes);

    for (std::size_t in_offset = 0; in_offset != lanes; ++in_offset)
    {
        for (std::size_t out_offset : {in_offset, (in_offset + 1) % lanes})
        {
            for (std::size_t count = 0; count <= max_count; ++count)
            {
                std::vector<T> expected(init.size(), T(7));
                {
                    std::vector<T> shifted(init.size(), T(7));
                    std::copy(
                        init.begin() + static_cast<std::ptrdiff_t>(in_offset),
                        init.begin() +
                            static_cast<std::ptrdiff_t>(in_offset + count),
                        shifted.begin() +
                            static_cast<std::ptrdiff_t>(out_offset));
                    adjacent_difference_elementwise(
                        shifted, expected, out_offset, out_offset + count);
                }

                auto const in_first =
                    init.begin() + static_cast<std::ptrdiff_t>(in_offset);
                auto const in_last =
                    in_first + static_cast<std::ptrdiff_t>(count);

                std::vector<T> c(init.size(), T(7));
                auto const dest =
                    c.begin() + static_cast<std::ptrdiff_t>(out_offset);
                HPX_TEST(
                    hpx::adjacent_difference(policy, in_first, in_last, dest,
                        op) == dest + static_cast<std::ptrdiff_t>(count));
                HPX_TEST(same_bytes(c, expected));

                std::vector<T> cr(init.size(), T(7));
                auto const dest_r =
                    cr.begin() + static_cast<std::ptrdiff_t>(out_offset);
                HPX_TEST(hpx::ranges::adjacent_difference(
                             policy, in_first, in_last, dest_r, op) ==
                    dest_r + static_cast<std::ptrdiff_t>(count));
                HPX_TEST(same_bytes(cr, expected));
            }
        }
    }
}

// in place (dest == first), which the sequential algorithm allows: the
// overlapping ranges keep the element-wise loop
template <typename ExPolicy, typename T, typename Op>
void test_in_place(ExPolicy&& policy, std::vector<T> const& init, Op op)
{
    std::vector<T> expected(init.size());
    adjacent_difference_elementwise(init, expected, 0, init.size());

    std::vector<T> v = init;
    HPX_TEST(hpx::adjacent_difference(
                 policy, v.begin(), v.end(), v.begin(), op) == v.end());
    HPX_TEST(same_bytes(v, expected));
}

// large ranges, with partitioning
template <typename ExPolicy, typename T, typename Op>
void test_large(ExPolicy&& policy, std::vector<T> const& init, Op op)
{
    std::vector<T> expected(init.size());
    adjacent_difference_elementwise(init, expected, 0, init.size());

    std::vector<T> c(init.size());
    HPX_TEST(hpx::adjacent_difference(
                 policy, init.begin(), init.end(), c.begin(), op) == c.end());
    HPX_TEST(same_bytes(c, expected));

    std::vector<T> cr(init.size());
    HPX_TEST(hpx::ranges::adjacent_difference(policy, init, cr.begin(), op) ==
        cr.end());
    HPX_TEST(same_bytes(cr, expected));
}

template <typename T, typename Op>
void test_type(Op op)
{
    using namespace hpx::execution;

    constexpr std::size_t lanes = lanes_of<T>;
    std::vector<T> const short_range = make_values<T>(6 * lanes + 3, 42);

    test_positions(seq, short_range, op);
    test_positions(par, short_range, op);
    test_positions(par_unseq, short_range, op);
    test_positions(simd, short_range, op);
    test_positions(par_simd, short_range, op);

    test_in_place(seq, short_range, op);
    test_in_place(simd, short_range, op);

    for (std::size_t size : {std::size_t(1000), std::size_t(100003)})
    {
        std::vector<T> const init = make_values<T>(size, 7);
        test_large(seq, init, op);
        test_large(par, init, op);
        test_large(par_unseq, init, op);
        test_large(par_simd, init, op);
        test_in_place(seq, init, op);
        test_in_place(simd, init, op);
    }
}

// Elements of an integral type narrower than int into a wider output: the
// element-wise loop subtracts the promoted values (0 - 1 gives -1), so the
// vectorpack policies must not subtract packs of the elements' type, which
// wrap around (0 - 1 gives 255 for unsigned char). std::minus<Out> takes
// only values, so it compiles only if no pack reaches it.
template <typename In, typename Out, typename Op>
void test_widening(Op op)
{
    using namespace hpx::execution;

    for (std::size_t size :
        {std::size_t(1), std::size_t(2), std::size_t(6 * lanes_of<In> + 3),
            std::size_t(1000), std::size_t(100003)})
    {
        std::vector<In> const init = make_values<In>(size, 11);
        std::vector<Out> expected(size);
        expected[0] = init[0];
        for (std::size_t i = 1; i != size; ++i)
        {
            expected[i] = static_cast<Out>(op(init[i], init[i - 1]));
        }

        auto const test_policy = [&](auto&& policy) {
            std::vector<Out> c(size);
            HPX_TEST(hpx::adjacent_difference(policy, init.begin(), init.end(),
                         c.begin(), op) == c.end());
            HPX_TEST(same_bytes(c, expected));

            std::vector<Out> cr(size);
            HPX_TEST(hpx::ranges::adjacent_difference(
                         policy, init, cr.begin(), op) == cr.end());
            HPX_TEST(same_bytes(cr, expected));
        };
        test_policy(seq);
        test_policy(par);
        test_policy(simd);
        test_policy(par_simd);
    }
}

template <typename T>
void test_type()
{
    test_type<T>(std::minus<>());
    test_type<T>(std::minus<T>());
}

int hpx_main()
{
    std::deque<int> const input{2, 5, 9};
    std::deque<int> const expected{2, 3, 4};
    auto in_place = input;
    auto const end = hpx::adjacent_difference(hpx::execution::simd,
        in_place.cbegin(), in_place.cend(), in_place.begin());
    HPX_TEST(end == in_place.end());
    HPX_TEST(in_place == expected);

    auto output = input;
    auto const out_end = hpx::adjacent_difference(
        hpx::execution::simd, input.begin(), input.end(), output.begin());
    HPX_TEST(out_end == output.end());
    HPX_TEST(output == expected);

    std::deque<int> empty;
    auto const empty_end = hpx::adjacent_difference(
        hpx::execution::simd, empty.cbegin(), empty.cend(), empty.begin());
    HPX_TEST(empty_end == empty.end());

    test_type<int>();
    test_type<std::int8_t>();
    test_type<std::uint8_t>();
    test_type<std::int16_t>();
    test_type<std::uint32_t>();
    test_type<std::int64_t>();
    test_type<float>();
    test_type<double>();

    test_widening<std::uint8_t, int>(std::minus<>());
    test_widening<std::uint8_t, int>(std::minus<int>());
    test_widening<std::int8_t, double>(std::minus<>());
    test_widening<std::uint16_t, std::int64_t>(std::minus<>());
    test_widening<std::int16_t, double>(std::minus<>());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
