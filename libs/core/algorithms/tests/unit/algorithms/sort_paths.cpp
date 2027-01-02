//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Exercises the code paths of hpx::sort: the radix sort for arithmetic keys
// with std::less and std::greater (integers, float and double, 128-bit
// integers where the compiler has them), the sample sort for other types and
// comparators, the block quicksort and the vectorized networks for short
// ranges, the presorted and reversed shortcuts, many equal keys, projections
// and move-only elements, sequentially and in parallel, with sizes from empty
// to large enough for several levels of parallel distribution. Every length
// around the vectorized networks is sorted, with the extreme floating point
// values among the keys, and 128-bit keys put radix digits across the
// boundary of their two 64-bit words.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/runtime.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(HPX_HAVE_DATAPAR_BITONIC_NETWORK) &&                               \
    !defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION) &&                            \
    !defined(HPX_HAVE_DATAPAR_DEFAULT_SVE)
// the vectorized networks customize the sort of the short ranges, also for
// the sequential policy, whose result they can't change (the leaves ask with
// the kind of the policy)
static_assert(
    hpx::parallel::detail::sort_short_range_size_t<hpx::parallel::detail::
            policy_kind_no_unseq_t<hpx::execution::sequenced_policy>>{}(
        std::type_identity<std::int32_t>{},
        std::type_identity<std::less<>>{}) != 0);
// double keys, sorted as 64-bit integers, take the networks where their packs
// have at least four lanes (not with two lanes, as with SSE2)
static_assert(
    (hpx::parallel::detail::sort_short_range_size_t<hpx::parallel::detail::
             policy_kind_no_unseq_t<hpx::execution::parallel_policy>>{}(
         std::type_identity<double>{},
         std::type_identity<std::greater<double>>{}) != 0) ==
    (hpx::parallel::traits::vector_pack_size_v<
         hpx::parallel::traits::vector_pack_type_t<std::uint64_t>> >= 4));
static_assert(
    hpx::parallel::detail::sort_short_range_size_t<hpx::parallel::detail::
            policy_kind_no_unseq_t<hpx::execution::simd_policy>>{}(
        std::type_identity<std::uint16_t>{},
        std::type_identity<std::less<std::uint16_t>>{}) != 0);
// the unsequenced policies take the networks of seq and par
static_assert(std::is_same_v<hpx::parallel::detail::policy_kind_no_unseq_t<
                                 hpx::execution::parallel_unsequenced_policy>,
    hpx::parallel::detail::policy_kind_no_unseq_t<
        hpx::execution::parallel_policy>>);
// the networks handle a pack of elements per step (float keys are sorted as
// unsigned integers of the same size)
static_assert(
    hpx::parallel::detail::sort_short_range_elements_per_step_t<hpx::parallel::
            detail::policy_kind_no_unseq_t<hpx::execution::sequenced_policy>>{}(
        std::type_identity<std::int32_t>{},
        std::type_identity<std::less<>>{}) ==
    hpx::parallel::traits::vector_pack_size_v<
        hpx::parallel::traits::vector_pack_type_t<std::int32_t>>);
static_assert(
    hpx::parallel::detail::sort_short_range_elements_per_step_t<hpx::parallel::
            detail::policy_kind_no_unseq_t<hpx::execution::simd_policy>>{}(
        std::type_identity<float>{},
        std::type_identity<std::greater<float>>{}) ==
    hpx::parallel::traits::vector_pack_size_v<
        hpx::parallel::traits::vector_pack_type_t<std::uint32_t>>);
static_assert(
    hpx::parallel::detail::sort_short_range_elements_per_step_t<hpx::parallel::
            detail::policy_kind_no_unseq_t<hpx::execution::sequenced_policy>>{}(
        std::type_identity<std::int32_t>{},
        std::type_identity<std::less_equal<>>{}) == 1);
// a comparison of unknown order keeps the default
static_assert(
    hpx::parallel::detail::sort_short_range_size_t<hpx::parallel::detail::
            policy_kind_no_unseq_t<hpx::execution::sequenced_policy>>{}(
        std::type_identity<std::int32_t>{},
        std::type_identity<std::less_equal<>>{}) == 0);
#endif

// the cores of the sample sort come from the element time only with
// parameters that use a run time; the default parameters of par do only
// with HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS
#if defined(HPX_HAVE_TASK_SIZE_DEFAULT_PARAMETERS)
static_assert(hpx::parallel::detail::ips_parameters_use_time_v<
    hpx::execution::parallel_policy>);
#else
static_assert(!hpx::parallel::detail::ips_parameters_use_time_v<
    hpx::execution::parallel_policy>);
#endif
static_assert(hpx::parallel::detail::ips_parameters_use_time_v<
    decltype(hpx::execution::par.with(
        hpx::execution::experimental::task_size_chunk_size()))>);

namespace {

    enum class pattern
    {
        random,
        few_distinct,
        all_equal,
        sorted,
        reversed,
        organ_pipe,
        sorted_with_noise,
    };

    constexpr pattern all_patterns[] = {pattern::random, pattern::few_distinct,
        pattern::all_equal, pattern::sorted, pattern::reversed,
        pattern::organ_pipe, pattern::sorted_with_noise};

    template <typename T>
    T make_key(std::uint64_t bits)
    {
        if constexpr (std::is_floating_point_v<T>)
        {
            // spread over many magnitudes and both signs
            auto const mantissa = static_cast<T>(bits % 1000003) / T(1000003);
            int const exponent = static_cast<int>((bits >> 20) % 40) - 20;
            T const value =
                mantissa * static_cast<T>(std::ldexp(1.0, exponent));
            return ((bits >> 63) != 0) ? -value : value;
        }
        else
        {
            return static_cast<T>(bits);
        }
    }

    template <typename T>
    std::vector<T> make_input(std::size_t n, pattern p, std::mt19937_64& gen)
    {
        std::vector<T> v(n);
        for (std::size_t i = 0; i != n; ++i)
        {
            switch (p)
            {
            case pattern::random:
                v[i] = make_key<T>(gen());
                break;
            case pattern::few_distinct:
                v[i] = make_key<T>(gen() % 7);
                break;
            case pattern::all_equal:
                v[i] = make_key<T>(42);
                break;
            case pattern::sorted:
            case pattern::reversed:
            case pattern::sorted_with_noise:
                v[i] = make_key<T>(i);
                break;
            case pattern::organ_pipe:
                v[i] = make_key<T>(i < n / 2 ? i : n - i);
                break;
            }
        }
        if (p == pattern::reversed)
            std::reverse(v.begin(), v.end());
        if (p == pattern::sorted_with_noise && n > 1)
        {
            for (std::size_t i = 0; i != n / 100 + 1; ++i)
                std::swap(v[gen() % n], v[gen() % n]);
        }
        if constexpr (std::is_floating_point_v<T>)
        {
            // both zeros
            if (n > 2 && p == pattern::random)
            {
                v[0] = T(-0.0);
                v[n / 2] = T(0.0);
            }
        }
        return v;
    }

    // runs f, which calls an algorithm with policy, and waits for the
    // result of a task policy
    template <typename Policy, typename F>
    void run(Policy const&, F&& f)
    {
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            f().get();
        else
            f();
    }

    // the result is sorted and a permutation of the input
    template <typename T, typename Comp>
    bool check_result(
        std::vector<T> const& input, std::vector<T> const& result, Comp comp)
    {
        if (!std::is_sorted(result.begin(), result.end(), comp))
            return false;
        std::vector<T> expected = input;
        std::sort(expected.begin(), expected.end(), comp);
        // equal under comp, and the same multiset of values
        if (!std::equal(expected.begin(), expected.end(), result.begin(),
                [&](T const& a, T const& b) {
                    return !comp(a, b) && !comp(b, a);
                }))
        {
            return false;
        }
        if constexpr (std::is_same_v<T, float> || std::is_same_v<T, double>)
        {
            // comp can't tell -0.0 from 0.0: the same multiset of bit
            // patterns keeps the sign of each zero
            using bits_type = std::conditional_t<sizeof(T) == 4, std::uint32_t,
                std::uint64_t>;
            auto const sorted_bits = [](std::vector<T> const& values) {
                std::vector<bits_type> bits(values.size());
                std::transform(values.begin(), values.end(), bits.begin(),
                    [](T value) { return std::bit_cast<bits_type>(value); });
                std::sort(bits.begin(), bits.end());
                return bits;
            };
            return sorted_bits(input) == sorted_bits(result);
        }
        else
        {
            return true;
        }
    }

    template <typename T, typename Policy, typename Comp>
    void check_sort(Policy&& policy, std::size_t n, pattern p, Comp comp,
        std::mt19937_64& gen, char const* what)
    {
        std::vector<T> const input = make_input<T>(n, p, gen);
        std::vector<T> v = input;
        run(policy,
            [&] { return hpx::sort(policy, v.begin(), v.end(), comp); });

        bool const ok = check_result(input, v, comp);
        HPX_TEST_MSG(ok, what);
        if (!ok)
        {
            std::cerr << what << ": n = " << n
                      << ", pattern = " << static_cast<int>(p) << "\n";
        }
    }

    // sizes around the network, sequential and parallel thresholds; a Debug
    // build sorts about ten times slower, so it leaves out the largest ones
    // (the test would otherwise not end within the time limit of the CI)
    std::vector<std::size_t> const sizes = {
        0, 1, 2, 3, 5, 16, 17, 31, 64, 100, 128, 129, 1000, 5000, 20000, 70000,
#if !defined(HPX_DEBUG)
        300000
#endif
    };

    // large enough for several levels of parallel distribution
#if defined(HPX_DEBUG)
    constexpr std::size_t large_size = 1000000;
#else
    constexpr std::size_t large_size = 3000000;
#endif

    template <typename T, typename Policy>
    void test_arithmetic(Policy policy, char const* name, std::mt19937_64& gen)
    {
        for (std::size_t n : sizes)
        {
            for (pattern p : all_patterns)
            {
                check_sort<T>(policy, n, p, std::less<>(), gen, name);
                check_sort<T>(policy, n, p, std::greater<T>(), gen, name);
            }
            // a comparator that isn't std::less or std::greater takes the
            // comparison-based paths
            check_sort<T>(
                policy, n, pattern::random,
                [](T const& a, T const& b) { return a < b; }, gen, name);
        }
        check_sort<T>(
            policy, large_size, pattern::random, std::less<>(), gen, name);
        check_sort<T>(policy, large_size, pattern::few_distinct,
            std::greater<T>(), gen, name);
    }

    template <typename Policy>
    void test_strings(Policy policy, std::mt19937_64& gen)
    {
        for (std::size_t n : {std::size_t(0), std::size_t(10),
                 std::size_t(1000), std::size_t(100000), std::size_t(500000)})
        {
            std::vector<std::string> input(n);
            for (auto& s : input)
                s = std::to_string(gen() % (n / 4 + 1));
            std::vector<std::string> v = input;
            run(policy, [&] { return hpx::sort(policy, v.begin(), v.end()); });
            HPX_TEST(check_result(input, v, std::less<>()));
        }
    }

    struct record
    {
        std::uint32_t key;
        std::uint32_t payload;
    };

    template <typename Policy>
    void test_projection(Policy policy, std::mt19937_64& gen)
    {
        for (std::size_t n : {std::size_t(100), std::size_t(300000)})
        {
            std::vector<record> v(n);
            for (std::size_t i = 0; i != n; ++i)
                v[i] = record{static_cast<std::uint32_t>(gen() % 1000),
                    static_cast<std::uint32_t>(i)};
            // the key of each payload: the records move as a whole
            std::vector<std::uint32_t> key_of(n);
            for (std::size_t i = 0; i != n; ++i)
                key_of[i] = v[i].key;
            run(policy, [&] {
                return hpx::ranges::sort(
                    policy, v, std::greater<>(), &record::key);
            });

            bool ok = std::is_sorted(v.begin(), v.end(),
                [](record const& a, record const& b) { return a.key > b.key; });
            std::vector<std::uint32_t> payloads(n);
            std::transform(v.begin(), v.end(), payloads.begin(),
                [](record const& r) { return r.payload; });
            std::sort(payloads.begin(), payloads.end());
            for (std::size_t i = 0; i != n; ++i)
                ok = ok && payloads[i] == i;
            for (record const& r : v)
                ok = ok && r.payload < n && r.key == key_of[r.payload];
            HPX_TEST(ok);
        }
    }

    template <typename Policy>
    void test_move_only(Policy policy)
    {
        std::size_t const n = 300000;
        std::vector<std::unique_ptr<std::size_t>> v;
        v.reserve(n);
        for (std::size_t i = 0; i != n; ++i)
            v.push_back(std::make_unique<std::size_t>((i * 7919) % n));

        run(policy, [&] {
            return hpx::sort(policy, v.begin(), v.end(),
                [](auto const& a, auto const& b) { return *a < *b; });
        });

        bool ok = true;
        for (std::size_t i = 0; i != n; ++i)
            ok = ok && v[i] && *v[i] == i;
        HPX_TEST(ok);
    }

    // move-only elements with an arithmetic key through a projection: the
    // radix and sample sorts need copies, so these take the task-based
    // quicksort, which has to pick its pivot without copying
    struct move_only_record
    {
        std::uint32_t key;
        std::unique_ptr<std::size_t> payload;
    };

    template <typename Policy>
    void test_move_only_projection(Policy policy, std::mt19937_64& gen)
    {
        for (std::size_t n : {std::size_t(100), std::size_t(300000)})
        {
            std::vector<move_only_record> v;
            v.reserve(n);
            std::vector<std::uint32_t> key_of(n);
            for (std::size_t i = 0; i != n; ++i)
            {
                key_of[i] = static_cast<std::uint32_t>(gen() % 1000);
                v.push_back(move_only_record{
                    key_of[i], std::make_unique<std::size_t>(i)});
            }
            run(policy, [&] {
                return hpx::ranges::sort(
                    policy, v, std::less<>(), &move_only_record::key);
            });

            bool ok = std::is_sorted(v.begin(), v.end(),
                [](move_only_record const& a, move_only_record const& b) {
                    return a.key < b.key;
                });
            std::vector<std::size_t> payloads(n);
            for (std::size_t i = 0; i != n; ++i)
            {
                ok = ok && v[i].payload;
                payloads[i] = v[i].payload ? *v[i].payload : n;
                // the key stays with its payload
                ok = ok && payloads[i] < n && v[i].key == key_of[payloads[i]];
            }
            std::sort(payloads.begin(), payloads.end());
            for (std::size_t i = 0; i != n; ++i)
                ok = ok && payloads[i] == i;
            HPX_TEST_MSG(ok, "move-only projection");
        }
    }

    // A projection that takes a non-const reference, which the ranges
    // algorithms accept: the sample and radix sorts compare copies through
    // T const&, so these take the other sorts.
    template <typename Policy>
    void test_non_const_projection(Policy policy, std::mt19937_64& gen)
    {
        for (std::size_t n : {std::size_t(100), std::size_t(100000)})
        {
            std::vector<record> v(n);
            for (std::size_t i = 0; i != n; ++i)
                v[i] = record{static_cast<std::uint32_t>(gen() % 1000),
                    static_cast<std::uint32_t>(i)};
            run(policy, [&] {
                return hpx::ranges::sort(policy, v, std::less<>(),
                    [](record& r) -> std::uint32_t { return r.key; });
            });
            HPX_TEST_MSG(std::is_sorted(v.begin(), v.end(),
                             [](record const& a, record const& b) {
                                 return a.key < b.key;
                             }),
                "non-const projection");
        }
    }

    // elements whose default constructor may throw: the sample and radix
    // sorts default-construct their buffers, so these take the other sorts
    struct throwing_default
    {
        // NOLINTNEXTLINE(modernize-use-equals-default)
        throwing_default() noexcept(false) {}
        explicit throwing_default(std::uint32_t k) noexcept
          : key(k)
        {
        }

        std::uint32_t key = 0;
    };

    static_assert(!std::is_nothrow_default_constructible_v<throwing_default>);

    template <typename Policy>
    void test_throwing_default(Policy policy, std::mt19937_64& gen)
    {
        std::size_t const n = 100000;
        std::vector<throwing_default> v;
        v.reserve(n);
        for (std::size_t i = 0; i != n; ++i)
            v.emplace_back(static_cast<std::uint32_t>(gen() % 100000));
        auto const by_key = [](throwing_default const& a,
                                throwing_default const& b) {
            return a.key < b.key;
        };
        run(policy,
            [&] { return hpx::sort(policy, v.begin(), v.end(), by_key); });
        HPX_TEST_MSG(std::is_sorted(v.begin(), v.end(), by_key),
            "throwing default constructor");
    }

    // values at the ends of the order of floating point keys
    template <typename T>
    T special_value(std::uint64_t bits)
    {
        using limits = std::numeric_limits<T>;
        switch (bits % 9)
        {
        case 0:
            return limits::infinity();
        case 1:
            return -limits::infinity();
        case 2:
            return T(-0.0);
        case 3:
            return T(0.0);
        case 4:
            return limits::denorm_min();
        case 5:
            return -limits::denorm_min();
        case 6:
            return (limits::max) ();
        case 7:
            return limits::lowest();
        default:
            return make_key<T>(bits);
        }
    }

    // every length up to beyond the vectorized networks (at most 128
    // elements, padded to whole packs), so that each padding and pack count
    // is used: through hpx::sort and, for integral keys, through
    // hpx::radix_sort, whose leaves of up to 128 elements take the networks
    // (with the packs of the policy: fixed_size_simd<N> of N lanes)
    template <typename T, typename Policy = hpx::execution::sequenced_policy>
    void test_small_sizes(
        std::mt19937_64& gen, char const* name, Policy policy = Policy())
    {
        for (std::size_t n = 0; n <= 260; ++n)
        {
            for (int variant = 0; variant != 3; ++variant)
            {
                std::vector<T> input(n);
                for (auto& x : input)
                {
                    std::uint64_t const bits = gen();
                    if constexpr (std::is_floating_point_v<T>)
                    {
                        x = variant == 2 ? special_value<T>(bits) :
                                           make_key<T>(bits);
                    }
                    else
                    {
                        // full range, or few distinct values
                        x = variant == 1 ? make_key<T>(bits % 5) :
                                           make_key<T>(bits);
                    }
                }

                auto check_order = [&](auto comp, auto&& sort) {
                    std::vector<T> v = input;
                    sort(v, comp);
                    bool const ok = check_result(input, v, comp);
                    HPX_TEST_MSG(ok, name);
                    if (!ok)
                    {
                        std::cerr << name << ": small size n = " << n
                                  << ", variant = " << variant << "\n";
                    }
                };
                auto with_sort = [&](std::vector<T>& v, auto comp) {
                    hpx::sort(policy, v.begin(), v.end(), comp);
                };
                check_order(std::less<T>(), with_sort);
                check_order(std::greater<T>(), with_sort);
                if constexpr (std::is_integral_v<T>)
                {
                    // hpx::radix_sort sorts integral keys in ascending order
                    check_order(std::less<T>(), [&](std::vector<T>& v, auto) {
                        hpx::radix_sort(policy, v.begin(), v.end());
                    });
                }
            }
        }
    }

#if defined(__SIZEOF_INT128__)
    __extension__ using int128 = __int128;
    __extension__ using uint128 = unsigned __int128;

    // 128-bit keys whose values span only the lowest Width bits (the digit
    // positions of the radix sort follow the highest bit in use, so most of
    // these widths put a digit across the boundary of the two 64-bit words),
    // and keys equal above bit 72 that differ only around that boundary
    template <typename T>
    T make_wide_key(std::mt19937_64& gen, unsigned width, bool around_64)
    {
        uint128 bits = (static_cast<uint128>(gen()) << 64) | gen();
        if (around_64)
        {
            uint128 const high = static_cast<uint128>(0x5a5a5a5a5a5a5a5aULL)
                << 64;
            uint128 const window = static_cast<uint128>(0xffff) << 56;
            bits = (high & ~window) | (bits & window);
        }
        else if (width < 128)
        {
            bits &= (static_cast<uint128>(1) << width) - 1;
        }
        // both signs for the signed keys (the complement can't overflow)
        if ((gen() & 1) != 0 && std::is_same_v<T, int128>)
            bits = ~bits;
        return static_cast<T>(bits);
    }

    // a Debug build leaves out the largest size, as for the other keys (see
    // sizes), which it sorts for each width
    std::vector<std::size_t> const wide_key_sizes = {1000, 70000,
#if !defined(HPX_DEBUG)
        300000
#endif
    };

    template <typename T, typename Policy>
    void test_wide_keys(Policy policy, std::mt19937_64& gen, char const* name)
    {
        for (unsigned width : {60u, 65u, 68u, 70u, 77u, 100u, 127u, 128u, 0u})
        {
            bool const around_64 = width == 0;
            for (std::size_t n : wide_key_sizes)
            {
                std::vector<T> input(n);
                for (auto& x : input)
                    x = make_wide_key<T>(gen, width, around_64);

                auto check_order = [&](auto comp, auto&& sort) {
                    std::vector<T> v = input;
                    run(policy, [&] { return sort(v, comp); });
                    bool const ok = check_result(input, v, comp);
                    HPX_TEST_MSG(ok, name);
                    if (!ok)
                    {
                        std::cerr << name << ": width = " << width
                                  << ", n = " << n << "\n";
                    }
                };
                auto with_sort = [&](std::vector<T>& v, auto comp) {
                    return hpx::sort(policy, v.begin(), v.end(), comp);
                };
                check_order(std::less<T>(), with_sort);
                check_order(std::greater<T>(), with_sort);
                if constexpr (std::is_integral_v<T>)
                {
                    // hpx::radix_sort takes the 128-bit keys where the
                    // standard library counts them as integral
                    check_order(std::less<T>(), [&](std::vector<T>& v, auto) {
                        return hpx::radix_sort(policy, v.begin(), v.end());
                    });
                }
            }
        }
    }
#endif

#if defined(HPX_HAVE_DATAPAR)
    // the sort of short ranges through its dispatch point for a vectorpack
    // policy, with the packs it names (fixed_size_simd<N> of N lanes): a
    // range it takes is sorted, one it declines is left to the caller, and
    // it takes every range of up to the size it reports
    template <typename Policy, typename T>
    void test_short_range_policy(std::mt19937_64& gen, char const* name)
    {
        using hpx::parallel::detail::sort_short_range_size_t;
        using hpx::parallel::detail::sort_short_range_t;
        using kind = hpx::parallel::detail::policy_kind_no_unseq_t<Policy>;

        auto check_order = [&](auto comp) {
            constexpr std::size_t size = sort_short_range_size_t<kind>{}(
                std::type_identity<T>{}, std::type_identity<decltype(comp)>{});
            for (std::size_t n = 0; n <= 2 * size + 3; ++n)
            {
                std::vector<T> input(n);
                for (auto& x : input)
                    x = make_key<T>(gen());
                std::vector<T> v = input;
                bool const taken =
                    sort_short_range_t<kind>{}(v.data(), n, comp);
                bool ok = taken || v == input;
                if (!taken)
                    std::sort(v.begin(), v.end(), comp);
                ok = ok && (taken || size == 0 || n > size) &&
                    check_result(input, v, comp);
                HPX_TEST_MSG(ok, name);
                if (!ok)
                {
                    std::cerr << name << ": short range n = " << n
                              << ", taken = " << taken << "\n";
                }
            }
        };
        check_order(std::less<T>());
        check_order(std::greater<T>());
    }

    template <typename Policy>
    void test_short_range_policy(std::mt19937_64& gen, char const* name)
    {
        test_short_range_policy<Policy, std::int16_t>(gen, name);
        test_short_range_policy<Policy, std::uint32_t>(gen, name);
        test_short_range_policy<Policy, std::int64_t>(gen, name);
        test_short_range_policy<Policy, float>(gen, name);
        test_short_range_policy<Policy, double>(gen, name);
    }
#endif

    template <typename Policy>
    void test_policy(Policy policy, std::mt19937_64& gen)
    {
        test_arithmetic<std::int8_t>(policy, "int8", gen);
        test_arithmetic<std::uint16_t>(policy, "uint16", gen);
        test_arithmetic<std::int32_t>(policy, "int32", gen);
        test_arithmetic<std::uint64_t>(policy, "uint64", gen);
        test_arithmetic<float>(policy, "float", gen);
        test_arithmetic<double>(policy, "double", gen);
#if defined(__SIZEOF_INT128__)
        test_arithmetic<int128>(policy, "int128", gen);
        test_wide_keys<int128>(policy, gen, "int128 wide keys");
        test_wide_keys<uint128>(policy, gen, "uint128 wide keys");
#endif
        test_strings(policy, gen);
        test_projection(policy, gen);
        test_move_only(policy);
        test_move_only_projection(policy, gen);
        test_non_const_projection(policy, gen);
        test_throwing_default(policy, gen);
    }

    // Parameters that don't use a run time return all cores when asked with
    // one, so with them the element time must not bypass the count rule:
    // a core for each min_per_core elements, none below seq_threshold.
    void test_core_choice()
    {
        namespace pd = hpx::parallel::detail;
        std::size_t const workers = hpx::get_num_worker_threads();
        std::chrono::nanoseconds const element_time(1);

        if constexpr (!pd::ips_parameters_use_time_v<
                          hpx::execution::parallel_policy>)
        {
            HPX_TEST_EQ(pd::ips_choose_sort_cores(hpx::execution::par, 65536,
                            2048, 4096, element_time),
                (std::min) (workers, std::size_t(32)));
            HPX_TEST_EQ(pd::ips_choose_sort_cores(hpx::execution::par, 4096,
                            2048, 4096, element_time),
                std::size_t(1));
        }

        // with parameters that use it, the time decides: a short sort runs
        // on one core, a long one on at most all of them
        auto const timed = hpx::execution::par.with(
            hpx::execution::experimental::task_size_chunk_size());
        HPX_TEST_EQ(pd::ips_choose_sort_cores(
                        timed, 16, 2048, 4096, std::chrono::nanoseconds(1)),
            std::size_t(1));
        std::size_t const long_sort = pd::ips_choose_sort_cores(
            timed, 1 << 24, 2048, 4096, std::chrono::microseconds(1));
        HPX_TEST(long_sort >= 1 && long_sort <= workers);
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = static_cast<unsigned int>(std::time(nullptr));
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::mt19937_64 gen(seed);

    test_small_sizes<std::int16_t>(gen, "int16 small sizes");
    test_small_sizes<std::uint16_t>(gen, "uint16 small sizes");
    test_small_sizes<std::int32_t>(gen, "int32 small sizes");
    test_small_sizes<std::uint32_t>(gen, "uint32 small sizes");
    test_small_sizes<std::int64_t>(gen, "int64 small sizes");
    test_small_sizes<std::uint64_t>(gen, "uint64 small sizes");
    test_small_sizes<float>(gen, "float small sizes");
    test_small_sizes<double>(gen, "double small sizes");

#if defined(HPX_HAVE_DATAPAR)
    {
        using namespace hpx::execution;
        test_short_range_policy<sequenced_policy>(gen, "seq short ranges");
        test_short_range_policy<unsequenced_policy>(gen, "unseq short ranges");
        test_short_range_policy<simd_policy>(gen, "simd short ranges");
        test_short_range_policy<fixed_size_simd_policy<1>>(
            gen, "fixed_size_simd<1> short ranges");
        test_short_range_policy<fixed_size_simd_policy<4>>(
            gen, "fixed_size_simd<4> short ranges");
        test_short_range_policy<fixed_size_simd_policy<8>>(
            gen, "fixed_size_simd<8> short ranges");
        test_short_range_policy<fixed_size_simd_policy<16>>(
            gen, "fixed_size_simd<16> short ranges");

        // the leaves of hpx::sort and hpx::radix_sort with the packs of
        // the policy
        test_small_sizes<std::int32_t>(gen, "int32 simd", simd);
        test_small_sizes<double>(gen, "double simd", simd);
        test_small_sizes<std::uint16_t>(gen, "uint16 par_simd", par_simd);
        test_small_sizes<std::int64_t>(
            gen, "int64 fixed_size_simd<4>", fixed_size_simd<4>);
        test_small_sizes<float>(
            gen, "float fixed_size_simd<16>", fixed_size_simd<16>);
        test_small_sizes<std::uint32_t>(
            gen, "uint32 fixed_size_simd<2>", fixed_size_simd<2>);
    }
#endif

    test_policy(hpx::execution::seq, gen);
    test_policy(hpx::execution::par, gen);
    test_policy(hpx::execution::par(hpx::execution::task), gen);

    test_core_choice();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
