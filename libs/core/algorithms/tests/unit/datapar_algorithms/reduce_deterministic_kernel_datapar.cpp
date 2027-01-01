//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// reduce_deterministic runs a kernel on packs for contiguous ranges of float
// and double. Its result has to be the same, bit by bit, as the one of the
// loop over the elements, for all policies and for all sizes of the chunks.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <limits>
#include <list>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

using seq_kind = detail::policy_kind_t<hpx::execution::sequenced_policy>;
using simd_kind = detail::policy_kind_t<hpx::execution::simd_policy>;
using unseq_kind = detail::policy_kind_t<hpx::execution::unsequenced_policy>;

unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

std::size_t random_below(std::size_t const n)
{
    return std::uniform_int_distribution<std::size_t>(0, n - 1)(gen);
}

///////////////////////////////////////////////////////////////////////////////
// the loop over the elements, whatever the policy
template <typename T, typename Iter>
T scalar_sum(Iter first, std::size_t count, T const init)
{
    return detail::deterministic_sum(
        first, [&](Iter const&) { return count-- == 0; }, init)
        .conv();
}

template <typename T>
bool same_bits(T const a, T const b)
{
    using bits =
        std::conditional_t<sizeof(T) == 8, std::uint64_t, std::uint32_t>;
    return std::bit_cast<bits>(a) == std::bit_cast<bits>(b) ||
        (std::isnan(a) && std::isnan(b));
}

template <typename Iter, typename T>
void test_policies(Iter first, std::size_t const count, T const init)
{
    using hpx::experimental::reduce_deterministic;

    T const expected = scalar_sum(first, count, init);
    auto const last = std::next(first, static_cast<std::ptrdiff_t>(count));
    hpx::execution::experimental::static_chunk_size const chunk(
        1 + count / (1 + random_below(9)));

    auto const test = [&](auto&& policy) {
        T const result = reduce_deterministic(policy, first, last, init);
        HPX_TEST_MSG(same_bits(result, expected),
            "count: " + std::to_string(count) +
                ", result: " + std::to_string(result) +
                ", expected: " + std::to_string(expected));
    };
    test(hpx::execution::seq);
    test(hpx::execution::simd);
    test(hpx::execution::par);
    test(hpx::execution::par_simd);
    test(hpx::execution::par.with(chunk));
    test(hpx::execution::par_simd.with(chunk));

    T const result = reduce_deterministic(
        hpx::execution::par(hpx::execution::task), first, last, init)
                         .get();
    HPX_TEST(same_bits(result, expected));
}

///////////////////////////////////////////////////////////////////////////////
enum class values
{
    similar,          // of similar magnitude
    all_exponents,    // of any magnitude
    zeros,
    denormal,
    large,
    largest,    // scaled, pairs of them add up to zero
    growing,    // the later ones need other parts
    integers,
    last
};

template <typename T>
std::vector<T> make_values(std::size_t const count, values const kind)
{
    using limits = std::numeric_limits<T>;
    constexpr int min_exp = limits::min_exponent;
    constexpr int max_exp = limits::max_exponent;

    std::uniform_real_distribution<T> value(-1, 1);
    auto const exponent = [](int const low, int const high) {
        return std::uniform_int_distribution<int>(low, high)(gen);
    };

    std::vector<T> result(count);
    std::size_t i = 0;
    std::generate(result.begin(), result.end(), [&]() -> T {
        ++i;
        switch (kind)
        {
        case values::similar:
            return std::ldexp(value(gen), exponent(-10, 10));
        case values::all_exponents:
            return std::ldexp(value(gen), exponent(min_exp, max_exp - 20));
        case values::denormal:
            return std::ldexp(value(gen), min_exp - 3);
        case values::large:
            return std::ldexp(value(gen), exponent(max_exp - 16, max_exp - 14));
        case values::largest:
            return std::ldexp(T(i % 2 == 0 ? -0.75 : 0.75), max_exp);
        case values::growing:
            return std::ldexp(
                value(gen), static_cast<int>(80 * i / count) - 40);
        case values::integers:
            return static_cast<T>(random_below(1000));
        default:
            return T(0);
        }
    });
    return result;
}

template <typename T>
void test_values()
{
    // around the smallest number of elements the kernel is run for, the ends
    // of its blocks, and more elements than can be added to a part at once
    std::vector<std::size_t> const sizes = {0, 1, 2, 7, 31, 32, 33, 39, 40, 41,
        63, 64, 65, 79, 80, 81, 127, 128, 129, 159, 160, 161, 255, 256, 257,
        511, 513, 1000, 1024, 4099, 40000, 1 + random_below(3000),
        1 + random_below(3000)};

    for (std::size_t const size : sizes)
    {
        for (int kind = 0; kind != static_cast<int>(values::last); ++kind)
        {
            // not aligned to the size of a pack
            std::size_t const offset = random_below(4);
            std::vector<T> v =
                make_values<T>(size + offset, static_cast<values>(kind));
            T const* const first = v.data() + offset;

            test_policies(first, size, T(0));
            test_policies(first, size, T(-3.25));
            if (size == 0)
                continue;

            if (static_cast<values>(kind) == values::largest)
            {
                std::size_t count = size;
                HPX_TEST(detail::deterministic_sum(
                    first, [&](T const*) { return count-- == 0; }, T(0))
                        .scales_elements());
            }

            using limits = std::numeric_limits<T>;
            for (T const special : {limits::infinity(), limits::quiet_NaN()})
            {
                std::size_t const pos = offset + random_below(size);
                T const old = v[pos];
                v[pos] = special;
                test_policies(first, size, T(0));
                v[pos] = old;
            }

            // infinities of both signs give NaN
            v[offset] = limits::infinity();
            v[offset + size - 1] = -limits::infinity();
            test_policies(first, size, T(0));
        }
    }
}

// The order of the elements doesn't change the result.
template <typename T>
void test_order()
{
    using hpx::experimental::reduce_deterministic;

    std::vector<T> v = make_values<T>(10007, values::similar);
    T const expected =
        reduce_deterministic(hpx::execution::seq, v.begin(), v.end(), T(0));
    for (int i = 0; i != 5; ++i)
    {
        std::shuffle(v.begin(), v.end(), gen);
        HPX_TEST(same_bits(expected,
            reduce_deterministic(
                hpx::execution::seq, v.begin(), v.end(), T(0))));
        HPX_TEST(same_bits(expected,
            reduce_deterministic(
                hpx::execution::par, v.begin(), v.end(), T(0))));
    }
}

///////////////////////////////////////////////////////////////////////////////
// The ranges and types the kernel doesn't take use the loop over the elements.
void test_other_ranges()
{
    using hpx::experimental::reduce_deterministic;

    std::vector<double> const v = make_values<double>(1000, values::similar);
    std::list<double> const l(v.begin(), v.end());
    double const expected = scalar_sum(v.begin(), v.size(), 0.0);
    HPX_TEST(same_bits(expected,
        reduce_deterministic(hpx::execution::seq, l.begin(), l.end(), 0.0)));
    HPX_TEST(same_bits(expected,
        reduce_deterministic(hpx::execution::simd, l.begin(), l.end(), 0.0)));

    // the elements are converted
    std::vector<float> const f = make_values<float>(1000, values::similar);
    double const expected_f = scalar_sum(f.begin(), f.size(), 0.0);
    HPX_TEST(same_bits(expected_f,
        reduce_deterministic(hpx::execution::seq, f.begin(), f.end(), 0.0)));
    HPX_TEST(same_bits(expected_f,
        reduce_deterministic(
            hpx::execution::par_simd, f.begin(), f.end(), 0.0)));
}

// Which calls run the kernel.
template <typename Kind, typename Iter, typename T>
constexpr bool applies =
    detail::datapar_reduce_deterministic_applies<Kind, Iter, T>();

template <typename T>
void test_applies()
{
    using iterator = typename std::vector<T>::iterator;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE)
    static_assert(applies<seq_kind, iterator, T>);
    static_assert(applies<simd_kind, iterator, T>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
    // the emulation runs each pack operation as a loop over the lanes, slower
    // than the loop over the elements
    static_assert(!applies<seq_kind, iterator, T>);
#endif

    static_assert(!applies<unseq_kind, iterator, T>);
    static_assert(!applies<seq_kind, typename std::list<T>::iterator, T>);
    static_assert(!applies<seq_kind, std::vector<int>::iterator, T>);
    static_assert(
        applies<seq_kind, iterator, T> == applies<seq_kind, T const*, T>);

    // The calls of the sequential policies are only sent to the kernel if the
    // vectorpack policies would run it as well.
    static_assert(
        !applies<seq_kind, iterator, T> || applies<simd_kind, iterator, T>);

    if constexpr (applies<seq_kind, iterator, T>)
    {
        static_assert(
            detail::parts_iteration_cost_v<
                detail::sequential_reduce_deterministic_t<seq_kind>, iterator,
                T>
                .bytes_factor.value() ==
            hpx::experimental::iteration_factors::reduce_deterministic_kernel
                .bytes_factor.value());
    }
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    test_applies<float>();
    test_applies<double>();
    test_values<float>();
    test_values<double>();
    test_order<float>();
    test_order<double>();
    test_other_ranges();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("seed,s",
        hpx::program_options::value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
