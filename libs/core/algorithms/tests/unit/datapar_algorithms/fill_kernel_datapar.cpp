//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// fill and fill_n called with the policies other than the vectorpack ones run
// the datapar kernel with to_simd(policy) where the result can't differ from
// the element-wise assignment (datapar_fill_applies), after memset where it
// can store the value. Check which calls do, the number of elements a call of
// the parallel loop body handles, and the results against std::fill. (With
// the emulation, these policies keep the element-wise loop.)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T, typename V = T,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool kernel = detail::datapar_fill_applies<ExPolicy, Iter, V>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD) ||                         \
    defined(HPX_HAVE_DATAPAR_EVE) || defined(HPX_HAVE_DATAPAR_SVE)
inline constexpr bool takes_kernel = true;

static_assert(kernel<seq_policy, int>);
static_assert(kernel<par_policy, double>);
static_assert(kernel<par_unseq_policy, std::uint8_t>);
static_assert(kernel<seq_policy, float, double>);
static_assert(kernel<seq_policy, std::int64_t, int>);
static_assert(kernel<seq_policy, int, int, int*>);
static_assert(
    kernel<std::decay_t<decltype(hpx::execution::par(hpx::execution::task))>,
        int>);
#elif defined(HPX_HAVE_DATAPAR_EMULATION)
inline constexpr bool takes_kernel = false;

// the emulation runs each pack operation as a loop over the lanes, slower
// than the element-wise loop
static_assert(!kernel<seq_policy, int>);
static_assert(!kernel<par_policy, double>);
#else
inline constexpr bool takes_kernel = false;
#endif

// the vectorpack policies always take the kernel where the iterator allows
static_assert(!kernel<simd_policy, int>);
static_assert(!kernel<par_simd_policy, int>);

// not for value types the backends don't put into packs, for values that
// aren't arithmetic or of the element type, for ranges that aren't
// contiguous, for volatile elements and volatile values
struct to_int
{
    operator int() const
    {
        return 3;
    }
};

static_assert(!kernel<seq_policy, bool>);
static_assert(!kernel<seq_policy, long double>);
static_assert(!kernel<seq_policy, int, to_int>);
static_assert(!kernel<seq_policy, int, int, std::deque<int>::iterator>);
static_assert(!kernel<seq_policy, int, int, int volatile*>);
static_assert(!kernel<seq_policy, int, int volatile>);
static_assert(!kernel<seq_policy, double, int volatile>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T, 0>>;

// A call of the parallel loop body handles a pack of the kernel's policy
// where the kernel applies, one element otherwise (par).
template <typename T, typename V>
void test_elements_per_call(V const value)
{
    using iteration = detail::fill_n_iteration<par_policy, V>;
    using iterator = typename std::vector<T>::iterator;

    std::size_t const expected =
        kernel<par_policy, T, V> ? lanes_of<T> : std::size_t(1);
    std::size_t const per_call =
        hpx::parallel::util::detail::elements_per_call<par_policy, iterator,
            iteration>::call(iteration{hpx::execution::par, value},
            hpx::threads::task_size::nano);
    HPX_TEST_EQ(per_call, expected);
}

///////////////////////////////////////////////////////////////////////////////
// The same bytes as std::fill (-0.0 and 0.0 compare equal).
template <typename T>
bool same_bytes(std::vector<T> const& a, std::vector<T> const& b)
{
    return a.size() == b.size() &&
        (a.empty() ||
            std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

// all counts up to a few packs, at every offset into a pack, the elements
// around the range unchanged
template <typename ExPolicy, typename T, typename V>
void test_positions(ExPolicy&& policy, V const value)
{
    constexpr std::size_t lanes = lanes_of<T>;
    std::size_t const max_count = 4 * lanes + 3;
    std::size_t const size = max_count + 2 * lanes;

    for (std::size_t offset = 0; offset != lanes; ++offset)
    {
        for (std::size_t count = 0; count <= max_count; ++count)
        {
            std::vector<T> expected(size, T(1));
            auto const e =
                expected.begin() + static_cast<std::ptrdiff_t>(offset);
            std::fill(e, e + static_cast<std::ptrdiff_t>(count), value);

            std::vector<T> v(size, T(1));
            auto const first = v.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const last = first + static_cast<std::ptrdiff_t>(count);
            hpx::fill(policy, first, last, value);
            HPX_TEST(same_bytes(v, expected));

            std::vector<T> r(size, T(1));
            auto const first_r =
                r.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const last_r = first_r + static_cast<std::ptrdiff_t>(count);
            HPX_TEST(
                hpx::ranges::fill(policy, first_r, last_r, value) == last_r);
            HPX_TEST(same_bytes(r, expected));

            std::vector<T> w(size, T(1));
            auto const first_n =
                w.begin() + static_cast<std::ptrdiff_t>(offset);
            HPX_TEST(hpx::fill_n(policy, first_n, count, value) ==
                first_n + static_cast<std::ptrdiff_t>(count));
            HPX_TEST(same_bytes(w, expected));
        }
    }
}

// large ranges, with partitioning
template <typename ExPolicy, typename T, typename V>
void test_large(ExPolicy&& policy, V const value)
{
    for (std::size_t size : {std::size_t(1000), std::size_t(100003)})
    {
        std::vector<T> expected(size, T(1));
        std::fill(expected.begin(), expected.end(), value);

        std::vector<T> v(size, T(1));
        hpx::fill(policy, v.begin(), v.end(), value);
        HPX_TEST(same_bytes(v, expected));

        std::vector<T> w(size, T(1));
        HPX_TEST(hpx::fill_n(policy, w.begin(), size, value) == w.end());
        HPX_TEST(same_bytes(w, expected));
    }
}

template <typename T, typename V>
void test_value(V const value)
{
    using namespace hpx::execution;

    test_positions<sequenced_policy const&, T>(seq, value);
    test_positions<parallel_policy const&, T>(par, value);
    test_positions<parallel_unsequenced_policy const&, T>(par_unseq, value);
    test_positions<simd_policy const&, T>(simd, value);

    test_large<sequenced_policy const&, T>(seq, value);
    test_large<parallel_policy const&, T>(par, value);
    test_large<parallel_unsequenced_policy const&, T>(par_unseq, value);
    test_large<par_simd_policy const&, T>(par_simd, value);

    test_elements_per_call<T>(value);
}

int hpx_main()
{
    // values memset can't store, of the element type and converted
    test_value<int>(3);
    test_value<int>(-7L);
    test_value<std::int64_t>(0x0102030405060708LL);
    test_value<std::uint16_t>(0x1234);
    test_value<float>(1.5f);
    test_value<float>(2.5f);
    test_value<double>(-0.0);
    test_value<double>(3);

    // values memset stores (it goes first, the results are the same)
    test_value<std::uint8_t>(0xab);
    test_value<int>(0);
    test_value<int>(-1);

    // a value the assignment converts with a conversion function is stored
    // element-wise
    test_positions<hpx::execution::parallel_policy const&, int>(
        hpx::execution::par, to_int{});
    test_elements_per_call<int>(to_int{});

    HPX_TEST((takes_kernel == kernel<seq_policy, int>) );

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
