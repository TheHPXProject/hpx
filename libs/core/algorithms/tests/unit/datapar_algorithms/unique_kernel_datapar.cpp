//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// unique and unique_copy called with the policies other than the vectorpack
// ones run the datapar kernels with to_simd(policy) where the result can't
// differ from the element-wise loop (datapar_unique_applies), also for the
// parts of the parallel algorithms. Check which calls do, and the results
// against the element-wise loop, also for floating point runs of -0.0, +0.0
// and NaN. (With the emulation, these policies keep the element-wise loop.)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <random>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T,
    typename Pred = hpx::parallel::detail::equal_to,
    typename Proj = hpx::identity,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool kernel =
    detail::datapar_unique_applies<ExPolicy, Iter, Pred, Proj>();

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
static_assert(kernel<seq_policy, float, std::equal_to<float>>);
static_assert(kernel<seq_policy, int, std::equal_to<>>);
static_assert(kernel<seq_policy, int, std::ranges::equal_to>);
static_assert(kernel<seq_policy, int, std::equal_to<>, std::identity>);
static_assert(kernel<seq_policy, int, std::equal_to<>, hpx::identity, int*>);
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

// not for value types the backends don't put into packs, predicates other
// than ==, typed comparisons of other types (they convert the elements),
// projections, ranges that aren't contiguous and volatile elements
inline constexpr auto equal_lambda = [](int a, int b) { return a == b; };

static_assert(!kernel<seq_policy, bool>);
static_assert(!kernel<seq_policy, long double>);
static_assert(!kernel<seq_policy, int, std::equal_to<long long>>);
static_assert(!kernel<seq_policy, double, std::equal_to<float>>);
static_assert(!kernel<seq_policy, int, std::less<>>);
static_assert(!kernel<seq_policy, int, std::decay_t<decltype(equal_lambda)>>);
static_assert(!kernel<seq_policy, int, std::equal_to<>, std::negate<>>);
static_assert(!kernel<seq_policy, int, std::equal_to<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(
    !kernel<seq_policy, int, std::equal_to<>, hpx::identity, int volatile*>);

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

// Runs of random lengths (1 to 2 * lanes + 1) of values from a short_range set,
// so that runs cross the packs at all positions and neighboring runs may
// repeat a value. For floating point, the set has -0.0, +0.0 and NaN.
template <typename T>
std::vector<T> make_runs(std::size_t size, unsigned seed)
{
    std::mt19937 gen(seed);
    std::vector<T> values;
    if constexpr (std::is_floating_point_v<T>)
    {
        values = {T(-0.0), T(0.0), std::numeric_limits<T>::quiet_NaN(), T(1.5),
            T(-2.25)};
    }
    else
    {
        values = {T(0), T(1), T(2), T(3)};
    }

    std::uniform_int_distribution<std::size_t> run_length(
        1, 2 * lanes_of<T> + 1);
    std::uniform_int_distribution<std::size_t> pick(0, values.size() - 1);

    std::vector<T> v;
    v.reserve(size);
    while (v.size() != size)
    {
        T const value = values[pick(gen)];
        for (std::size_t n = run_length(gen); n != 0 && v.size() != size; --n)
        {
            v.push_back(value);
        }
    }
    return v;
}

// the element-wise unique of v[first, last), the end of the kept elements
template <typename T>
std::size_t unique_elementwise(
    std::vector<T>& v, std::size_t first, std::size_t last)
{
    if (first == last)
    {
        return last;
    }
    std::size_t result = first;
    for (std::size_t i = first + 1; i != last; ++i)
    {
        if (v[result] == v[i])
        {
            continue;
        }
        ++result;
        if (result != i)
        {
            v[result] = v[i];
        }
    }
    return result + 1;
}

// all counts up to a few packs, at every offset into a pack: unique keeps
// the elements unique_elementwise keeps, in the same bytes, and leaves the
// elements around the range unchanged; unique_copy copies them to the same
// offset of an output range, the elements after them unchanged
template <typename ExPolicy, typename T>
void test_positions(ExPolicy&& policy, std::vector<T> const& init)
{
    constexpr std::size_t lanes = lanes_of<T>;
    std::size_t const max_count = 4 * lanes + 3;
    HPX_TEST(init.size() >= max_count + 2 * lanes);

    for (std::size_t offset = 0; offset != lanes; ++offset)
    {
        for (std::size_t count = 0; count <= max_count; ++count)
        {
            std::size_t const last = offset + count;
            std::vector<T> expected = init;
            std::size_t const kept_end =
                unique_elementwise(expected, offset, last);

            auto const check_unique = [&](std::vector<T> const& v,
                                          std::size_t end) {
                HPX_TEST_EQ(end, kept_end);
                HPX_TEST(same_bytes(v.data(), expected.data(), kept_end));
                HPX_TEST(same_bytes(
                    v.data() + last, init.data() + last, init.size() - last));
            };

            std::vector<T> v = init;
            auto const first = v.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const end = hpx::unique(
                policy, first, v.begin() + static_cast<std::ptrdiff_t>(last));
            check_unique(v, static_cast<std::size_t>(end - v.begin()));

            std::vector<T> r = init;
            auto const first_r =
                r.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const last_r = r.begin() + static_cast<std::ptrdiff_t>(last);
            auto const sub = hpx::ranges::unique(policy, first_r, last_r);
            HPX_TEST(sub.end() == last_r);
            check_unique(r, static_cast<std::size_t>(sub.begin() - r.begin()));

            // unique_copy
            std::vector<T> expected_copy(init.size(), T(7));
            std::size_t const kept = kept_end - offset;
            std::copy(expected.begin() + static_cast<std::ptrdiff_t>(offset),
                expected.begin() + static_cast<std::ptrdiff_t>(kept_end),
                expected_copy.begin() + static_cast<std::ptrdiff_t>(offset));

            auto const in_first =
                init.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const in_last =
                init.begin() + static_cast<std::ptrdiff_t>(last);

            std::vector<T> c(init.size(), T(7));
            auto const dest = c.begin() + static_cast<std::ptrdiff_t>(offset);
            HPX_TEST(hpx::unique_copy(policy, in_first, in_last, dest) ==
                dest + static_cast<std::ptrdiff_t>(kept));
            HPX_TEST(same_bytes(c, expected_copy));

            std::vector<T> cr(init.size(), T(7));
            auto const dest_r =
                cr.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const result =
                hpx::ranges::unique_copy(policy, in_first, in_last, dest_r);
            HPX_TEST(result.in == in_last);
            HPX_TEST(result.out == dest_r + static_cast<std::ptrdiff_t>(kept));
            HPX_TEST(same_bytes(cr, expected_copy));
        }
    }
}

// large ranges, with partitioning: all elements equal, all different, runs
template <typename ExPolicy, typename T, typename Pred = std::equal_to<>>
void test_large(ExPolicy&& policy, std::vector<T> const& init, Pred pred = {})
{
    std::vector<T> expected = init;
    std::size_t const kept = unique_elementwise(expected, 0, expected.size());

    std::vector<T> v = init;
    auto const end = hpx::unique(policy, v.begin(), v.end(), pred);
    HPX_TEST_EQ(static_cast<std::size_t>(end - v.begin()), kept);
    HPX_TEST(same_bytes(v.data(), expected.data(), kept));

    std::vector<T> c(init.size(), T(7));
    auto const out =
        hpx::unique_copy(policy, init.begin(), init.end(), c.begin(), pred);
    HPX_TEST_EQ(static_cast<std::size_t>(out - c.begin()), kept);
    HPX_TEST(same_bytes(c.data(), expected.data(), kept));
    std::vector<T> const untouched(init.size() - kept, T(7));
    HPX_TEST(same_bytes(c.data() + kept, untouched.data(), untouched.size()));

    std::vector<T> r = init;
    auto const sub = hpx::ranges::unique(policy, r);
    HPX_TEST_EQ(static_cast<std::size_t>(sub.begin() - r.begin()), kept);
    HPX_TEST(same_bytes(r.data(), expected.data(), kept));
}

template <typename T>
void test_type()
{
    using namespace hpx::execution;

    constexpr std::size_t lanes = lanes_of<T>;
    std::vector<T> const short_range = make_runs<T>(6 * lanes + 3, 42);

    test_positions(seq, short_range);
    test_positions(par, short_range);
    test_positions(par_unseq, short_range);
    test_positions(simd, short_range);
    test_positions(par_simd, short_range);

    for (std::size_t size : {std::size_t(1000), std::size_t(100003)})
    {
        std::vector<std::vector<T>> inits;
        inits.push_back(make_runs<T>(size, 7));
        inits.emplace_back(size, T(1));
        std::vector<T> different(size);
        for (std::size_t i = 0; i != size; ++i)
        {
            different[i] = static_cast<T>(i % 100);
        }
        // a long prefix without equal neighbors, then runs (the kernel
        // finds the first equal neighbor before it moves elements)
        std::vector<T> prefix_then_runs = make_runs<T>(size, 11);
        std::copy(different.begin(),
            different.begin() + static_cast<std::ptrdiff_t>(size / 3 + 5),
            prefix_then_runs.begin());
        inits.push_back(std::move(prefix_then_runs));

        // repeated elements only in one half: the parallel unique moves the
        // kept elements of the parts after many dropped elements to the
        // territories of the parts before them, after a few only their first
        // elements
        std::vector<T> repeats_then_different = different;
        std::fill(repeats_then_different.begin(),
            repeats_then_different.begin() +
                static_cast<std::ptrdiff_t>(size / 2),
            T(3));
        inits.push_back(std::move(repeats_then_different));
        std::vector<T> different_then_repeats = different;
        std::fill(different_then_repeats.begin() +
                static_cast<std::ptrdiff_t>(size / 2),
            different_then_repeats.end(), T(3));
        inits.push_back(std::move(different_then_repeats));

        // a few repeated elements
        std::vector<T> few_repeats = different;
        for (std::size_t i = 1; i < size; i += 997)
        {
            few_repeats[i] = few_repeats[i - 1];
        }
        inits.push_back(std::move(few_repeats));
        inits.push_back(std::move(different));

        // random values from a few (half of the elements dropped, the
        // parallel unique moves the kept elements of a part to the
        // territories of the parts before it, in rounds), or more
        std::mt19937 gen(13);
        for (int range : {2, 6, 1000})
        {
            std::uniform_int_distribution<int> dist(0, range - 1);
            std::vector<T> random(size);
            for (auto& value : random)
            {
                value = static_cast<T>(dist(gen));
            }
            inits.push_back(std::move(random));
        }

        using hpx::execution::experimental::auto_chunk_size;
        for (auto const& init : inits)
        {
            test_large(seq, init);
            test_large(par, init);
            test_large(par_unseq, init);
            test_large(par_simd, init);

            // the parallel algorithms with a predicate that doesn't take the
            // kernels (each part runs the element-wise loop)
            auto const equal = [](T a, T b) { return a == b; };
            test_large(par, init, equal);

            // with executor parameters that run a first part to time the
            // iterations, and with many parts
            test_large(
                par.with(auto_chunk_size(std::chrono::microseconds(1))), init);
            test_large(par.with(hpx::execution::experimental::static_chunk_size(
                           std::size_t(17))),
                init);
        }
    }
}

// a range large enough that the parallel unique moves the kept elements of
// the parts with tasks that wait for each other (for fewer elements it moves
// them one after the other, that's faster)
void test_parallel_moves()
{
    using namespace hpx::execution;

    std::mt19937 gen(17);
    for (int range : {2, 6})
    {
        std::uniform_int_distribution<int> dist(0, range - 1);
        std::vector<int> init(1000003);
        for (auto& value : init)
        {
            value = dist(gen);
        }
        test_large(par, init);
        test_large(par_unseq, init);
        test_large(par.with(hpx::execution::experimental::static_chunk_size(
                       std::size_t(1000))),
            init);
    }
}

int hpx_main()
{
    test_parallel_moves();
    test_type<int>();
    test_type<std::uint8_t>();
    test_type<std::int64_t>();
    test_type<float>();
    test_type<double>();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
