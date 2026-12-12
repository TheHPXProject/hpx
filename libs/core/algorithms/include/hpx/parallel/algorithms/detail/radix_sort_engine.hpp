//  Copyright (c) 2026 Arivoli Ramamoorthy
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The in-place parallel MSD radix sort (IPS^2Ra, Axtmann et al., ACM TOPC
// 2022) that hpx::sort uses for builtin keys: the key traits, a counting sort
// for the last byte, an LSD radix sort for short ranges, a blockwise
// sequential MSD radix sort and the parallel engine.

#pragma once

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/projected.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/ips_distribution.hpp>
#include <hpx/parallel/algorithms/detail/pdq_block_sort.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <exception>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <ratio>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Unified bijective order-preserving key lifting (integers, bool, int128,
    // IEEE-754 float/double) of the radix sort.
    template <typename T>
    struct sort_is_int128 : std::false_type
    {
    };
#if defined(__SIZEOF_INT128__)
    __extension__ using sort_int128_t = __int128;
    __extension__ using sort_uint128_t = unsigned __int128;
    template <>
    struct sort_is_int128<sort_int128_t> : std::true_type
    {
    };
    template <>
    struct sort_is_int128<sort_uint128_t> : std::true_type
    {
    };
#endif

    template <typename T>
    inline constexpr bool sort_is_radix_key_v =
        std::is_integral_v<T> || sort_is_int128<T>::value ||
        ((std::is_same_v<T, float> && std::numeric_limits<float>::is_iec559 &&
             sizeof(float) == 4) ||
            (std::is_same_v<T, double> &&
                std::numeric_limits<double>::is_iec559 && sizeof(double) == 8));

    template <typename T, typename Enable = void>
    struct sort_radix_key_traits;

    template <typename T>
    struct sort_radix_key_traits<T,
        std::enable_if_t<std::is_integral_v<T> && std::is_unsigned_v<T> &&
            !std::is_same_v<T, bool> && !sort_is_int128<T>::value>>
    {
        using unsigned_type = T;
        static constexpr int num_bits = static_cast<int>(sizeof(T) * 8);
        static constexpr unsigned_type lift(T v) noexcept
        {
            return v;
        }
        static constexpr T unlift(unsigned_type u) noexcept
        {
            return u;
        }
    };
    template <>
    struct sort_radix_key_traits<bool>
    {
        using unsigned_type = std::uint8_t;
        static constexpr int num_bits = 8;
        static constexpr unsigned_type lift(bool v) noexcept
        {
            return v ? 1u : 0u;
        }
        static constexpr bool unlift(unsigned_type u) noexcept
        {
            return u != 0u;
        }
    };
    template <typename T>
    struct sort_radix_key_traits<T,
        std::enable_if_t<std::is_integral_v<T> && std::is_signed_v<T> &&
            !sort_is_int128<T>::value>>
    {
        using unsigned_type = std::make_unsigned_t<T>;
        static constexpr int num_bits = static_cast<int>(sizeof(T) * 8);
        static constexpr unsigned_type sign_bit = unsigned_type(1)
            << (num_bits - 1);
        static constexpr unsigned_type lift(T v) noexcept
        {
            return static_cast<unsigned_type>(v) ^ sign_bit;
        }
        static constexpr T unlift(unsigned_type u) noexcept
        {
            return static_cast<T>(u ^ sign_bit);
        }
    };
#if defined(__SIZEOF_INT128__)
    template <>
    struct sort_radix_key_traits<sort_uint128_t>
    {
        using unsigned_type = sort_uint128_t;
        static constexpr int num_bits = 128;
        static constexpr unsigned_type lift(sort_uint128_t v) noexcept
        {
            return v;
        }
        static constexpr sort_uint128_t unlift(unsigned_type u) noexcept
        {
            return u;
        }
    };
    template <>
    struct sort_radix_key_traits<sort_int128_t>
    {
        using unsigned_type = sort_uint128_t;
        static constexpr int num_bits = 128;
        static constexpr unsigned_type sign_bit = unsigned_type(1) << 127;
        static constexpr unsigned_type lift(sort_int128_t v) noexcept
        {
            return static_cast<unsigned_type>(v) ^ sign_bit;
        }
        static constexpr sort_int128_t unlift(unsigned_type u) noexcept
        {
            return static_cast<sort_int128_t>(u ^ sign_bit);
        }
    };
#endif
    template <typename T>
    struct sort_radix_key_traits<T,
        std::enable_if_t<std::is_same_v<T, float> || std::is_same_v<T, double>>>
    {
        using unsigned_type = std::conditional_t<std::is_same_v<T, float>,
            std::uint32_t, std::uint64_t>;
        static constexpr int num_bits = static_cast<int>(sizeof(T) * 8),
                             sh = num_bits - 1;
        static constexpr unsigned_type sign = unsigned_type(1) << sh;
        static inline unsigned_type lift(T v) noexcept
        {
            unsigned_type const u = std::bit_cast<unsigned_type>(v);
            return u ^
                (static_cast<unsigned_type>(unsigned_type(0) - (u >> sh)) |
                    sign);
        }
        static inline T unlift(unsigned_type u) noexcept
        {
            return std::bit_cast<T>(
                u ^ (((u >> sh) - unsigned_type(1)) | sign));
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Iter, typename Proj>
    using radix_sort_key_t = std::decay_t<decltype(HPX_INVOKE(
        std::declval<Proj&>(), *std::declval<Iter>()))>;

    template <typename T, bool Descending>
    [[nodiscard]] HPX_FORCEINLINE
        typename sort_radix_key_traits<T>::unsigned_type
        sort_lift_key(T const& v) noexcept
    {
        auto u = sort_radix_key_traits<T>::lift(v);
        if constexpr (Descending)
            return static_cast<decltype(u)>(~u);
        else
            return u;
    }
    template <typename T, bool Descending>
    [[nodiscard]] HPX_FORCEINLINE T sort_unlift_key(
        typename sort_radix_key_traits<T>::unsigned_type u) noexcept
    {
        using U = typename sort_radix_key_traits<T>::unsigned_type;
        if constexpr (Descending)
            return sort_radix_key_traits<T>::unlift(static_cast<U>(~u));
        else
            return sort_radix_key_traits<T>::unlift(u);
    }
    template <typename U>
    [[nodiscard]] constexpr int sort_bit_width_u(U x) noexcept
    {
        if constexpr (sizeof(U) == 16)
        {
            auto const hi = static_cast<std::uint64_t>(x >> 64);
            return hi != 0 ?
                (64 + static_cast<int>(std::bit_width(hi))) :
                static_cast<int>(std::bit_width(static_cast<std::uint64_t>(x)));
        }
        else
            return static_cast<int>(
                std::bit_width(static_cast<std::make_unsigned_t<U>>(x)));
    }
    template <unsigned Shift, unsigned Bits, typename U>
    [[nodiscard]] HPX_FORCEINLINE std::size_t sort_extract_const_digit(
        U u) noexcept
    {
        constexpr std::size_t mask = (std::size_t(1) << Bits) - 1;
        // Shift the whole key (also for 128-bit keys) and truncate afterwards,
        // so that a digit may span the boundary between the two 64-bit words.
        return static_cast<std::size_t>(u >> Shift) & mask;
    }
    template <typename U>
    [[nodiscard]] HPX_FORCEINLINE std::size_t sort_extract_rt_masked(
        U u, int shift, std::size_t mask) noexcept
    {
        HPX_ASSERT(shift >= 0 && shift < static_cast<int>(sizeof(U) * 8));
        return static_cast<std::size_t>(u >> shift) & mask;
    }
    template <unsigned Bits, typename U>
    [[nodiscard]] HPX_FORCEINLINE std::size_t sort_extract_rt_digit(
        U u, unsigned shift) noexcept
    {
        return sort_extract_rt_masked(
            u, static_cast<int>(shift), (std::size_t(1) << Bits) - 1);
    }

    inline constexpr int radix_sort_bits_per_pass = 8;
    inline constexpr std::size_t radix_sort_buckets = 256;
    inline constexpr std::size_t radix_sort_bucket_mask = 255;
    inline constexpr std::size_t radix_sort_min_task_size = std::size_t(1)
        << 14;

    // A radix pass over an element (classification, block permutation and
    // cleanup, with scattered writes; a counting sort's count and scatter)
    // takes about this many times the run time of the bytes of the element
    // it reads and writes. Measured on one core with
    // libs/core/algorithms/tests/performance/benchmark_sort.cpp for uniformly
    // distributed keys.
    using radix_pass_factor = std::ratio<16>;

    // The run time of passes radix passes over one element of type T on one
    // core, from which the executor chooses the number of cores of a sort
    // (see ips_choose_sort_cores): the time of the bytes of the element it
    // reads and writes (see iteration_memory_task_size), which follows from
    // the configured or measured memory rates; null_duration if it is zero.
    template <typename T>
    [[nodiscard]] hpx::chrono::steady_duration radix_sort_element_time(
        std::size_t const passes) noexcept
    {
        std::int64_t const time = static_cast<std::int64_t>(passes) *
            util::detail::iteration_memory_task_size(2 * sizeof(T),
                static_cast<float>(radix_pass_factor::num) /
                    static_cast<float>(radix_pass_factor::den))
                .time.count();
        if (time <= 0)
            return hpx::chrono::null_duration;
        return hpx::chrono::picoseconds(time);
    }

    // The passes of a radix sort of n elements: one of 8 bits per level of
    // the distribution, plus one for the sort of the leaves.
    [[nodiscard]] constexpr std::size_t radix_sort_passes(
        std::size_t const n) noexcept
    {
        return (static_cast<std::size_t>(std::bit_width(n)) + 7) / 8 + 1;
    }

    ///////////////////////////////////////////////////////////////////////////
    // High-throughput radix kernels (counting sort, fused LSD, blockwise MSD).
    namespace radix_detail {
        template <typename ExPolicy, typename T, bool Descending>
        inline void pdq_sort_order(T* ptr, std::size_t n)
        {
            if constexpr (Descending)
            {
                std::greater<T> comp{};
                pdq_block_sort<ExPolicy>(ptr, ptr + n, comp);
            }
            else
            {
                std::less<T> comp{};
                pdq_block_sort<ExPolicy>(ptr, ptr + n, comp);
            }
        }
        template <typename ExPolicy, typename T, bool Descending>
        inline void sort_small_radix_leaf(T* ptr, std::size_t n) noexcept
        {
            if (n <= 1)
                return;
            using comp_type =
                std::conditional_t<Descending, std::greater<T>, std::less<T>>;
            if (sort_short_range_t<ExPolicy>{}(ptr, n, comp_type{}))
                return;
            pdq_sort_order<ExPolicy, T, Descending>(ptr, n);
        }
        // 256 counters fill whole cache lines; the array of these is allocated
        // 64-byte aligned (ips_alloc_aligned_raw), so workers don't share lines.
        struct hist256
        {
            std::size_t c[256];
        };

        template <typename T, bool Descending>
        HPX_FORCEINLINE void hist_low_byte_4way(T const* ptr, std::size_t lo,
            std::size_t hi, std::size_t* dst) noexcept
        {
            std::uint32_t c0[256]{}, c1[256]{}, c2[256]{}, c3[256]{};
            std::size_t i = lo;
            for (; i + 4 <= hi; i += 4)
            {
                ++c0[static_cast<std::size_t>(
                    sort_lift_key<T, Descending>(ptr[i + 0]) & 0xFFu)];
                ++c1[static_cast<std::size_t>(
                    sort_lift_key<T, Descending>(ptr[i + 1]) & 0xFFu)];
                ++c2[static_cast<std::size_t>(
                    sort_lift_key<T, Descending>(ptr[i + 2]) & 0xFFu)];
                ++c3[static_cast<std::size_t>(
                    sort_lift_key<T, Descending>(ptr[i + 3]) & 0xFFu)];
            }
            for (; i < hi; ++i)
                ++c0[static_cast<std::size_t>(
                    sort_lift_key<T, Descending>(ptr[i]) & 0xFFu)];
            for (std::size_t b = 0; b < 256; ++b)
                dst[b] =
                    static_cast<std::size_t>(c0[b]) + c1[b] + c2[b] + c3[b];
        }

        template <unsigned... Bits>
        struct digit_schedule
        {
            static constexpr std::size_t num_passes = sizeof...(Bits);
            static constexpr std::array<unsigned, num_passes> bits = {
                {Bits...}};
            static constexpr auto shifts = []() constexpr noexcept {
                std::array<unsigned, num_passes> s{};
                unsigned acc = 0;
                for (std::size_t i = 0; i < num_passes; ++i)
                {
                    s[i] = acc;
                    acc += bits[i];
                }
                return s;
            }();
            static constexpr auto bin_off = []() constexpr noexcept {
                std::array<std::size_t, num_passes> o{};
                std::size_t acc = 0;
                for (std::size_t i = 0; i < num_passes; ++i)
                {
                    o[i] = acc;
                    acc += (std::size_t(1) << bits[i]);
                }
                return o;
            }();
            static constexpr std::size_t total_bins =
                ((std::size_t(1) << Bits) + ...);
        };

        template <typename T, bool Descending, unsigned Bits>
        inline void seq_lsd_scatter_pass(T const* HPX_RESTRICT src,
            T* HPX_RESTRICT dst, std::size_t n, unsigned shift,
            std::size_t* HPX_RESTRICT hp) noexcept
        {
            for (std::size_t i = 0; i < n; ++i)
            {
                T const v = src[i];
                dst[hp[sort_extract_rt_digit<Bits>(
                    sort_lift_key<T, Descending>(v), shift)]++] = v;
            }
        }

        // Single-pass L1/L2-cached sequential blockwise in-place 8-bit MSD partition.
        template <typename T, bool Descending>
        inline void distribute_seq_blockwise(T* ptr, std::size_t n, int shift,
            T* slab, std::size_t B, std::size_t (&bucket_start)[257],
            std::size_t& single_bucket,
            typename sort_radix_key_traits<T>::unsigned_type& xor_diff) noexcept
        {
            using U = typename sort_radix_key_traits<T>::unsigned_type;
            std::size_t const B_shift =
                                  static_cast<std::size_t>(std::countr_zero(B)),
                              B_mask = B - 1;
            std::size_t counts[256]{}, written = 0;
            std::uint16_t buf_len[256]{};
            U const k0 = sort_lift_key<T, Descending>(ptr[0]);
            U xdiff = 0;

            for (std::size_t i = 0; i < n; ++i)
            {
                T const v = ptr[i];
                U const k = sort_lift_key<T, Descending>(v);
                xdiff |= (k ^ k0);
                std::size_t const b = sort_extract_rt_masked(k, shift, 0xFFu);
                ++counts[b];
                std::uint16_t len = buf_len[b];
                T* dst = slab + (b << B_shift);
                dst[len++] = v;
                if (len == B) [[unlikely]]
                {
                    std::memcpy(ptr + written, dst, B * sizeof(T));
                    written += B;
                    len = 0;
                }
                buf_len[b] = len;
            }
            xor_diff = xdiff;

            std::size_t sum = 0, single = 256;
            for (std::size_t b = 0; b < 256; ++b)
            {
                if (counts[b] == n)
                    single = b;
                bucket_start[b] = sum;
                sum += counts[b];
            }
            bucket_start[256] = sum;
            single_bucket = single;

            std::size_t write[256];
            std::ptrdiff_t read[256];
            for (std::size_t b = 0; b < 256; ++b)
            {
                write[b] = (bucket_start[b] + B_mask) & ~B_mask;
                std::size_t const aend =
                    (bucket_start[b + 1] + B_mask) & ~B_mask;
                read[b] =
                    static_cast<std::ptrdiff_t>((std::min) (aend, written)) -
                    static_cast<std::ptrdiff_t>(B);
            }

            T* swap_buf[2] = {slab + (std::size_t(256) << B_shift),
                slab + (std::size_t(257) << B_shift)};
            T* overflow = slab + (std::size_t(258) << B_shift);
            bool has_overflow = false;
            HPX_UNUSED(has_overflow);

            if (single != 256)
                write[single] = written;
            else
            {
                for (std::size_t src = 0; src < 256; ++src)
                {
                    while (read[src] >= static_cast<std::ptrdiff_t>(write[src]))
                    {
                        std::size_t const r =
                            static_cast<std::size_t>(read[src]);
                        read[src] -= static_cast<std::ptrdiff_t>(B);
                        int cur = 0;
                        std::memcpy(swap_buf[cur], ptr + r, B * sizeof(T));
                        std::size_t dest = sort_extract_rt_masked(
                            sort_lift_key<T, Descending>(swap_buf[cur][0]),
                            shift, 0xFFu);
                        for (;;)
                        {
                            std::size_t const w = write[dest];
                            write[dest] += B;
                            if (static_cast<std::ptrdiff_t>(w) > read[dest])
                            {
                                if (w + B > n)
                                {
                                    HPX_ASSERT(!has_overflow);
                                    std::memcpy(
                                        overflow, swap_buf[cur], B * sizeof(T));
                                    has_overflow = true;
                                }
                                else
                                    std::memcpy(
                                        ptr + w, swap_buf[cur], B * sizeof(T));
                                break;
                            }
                            std::size_t const evicted = sort_extract_rt_masked(
                                sort_lift_key<T, Descending>(ptr[w]), shift,
                                0xFFu);
                            if (evicted == dest)
                                continue;
                            std::memcpy(
                                swap_buf[1 - cur], ptr + w, B * sizeof(T));
                            std::memcpy(ptr + w, swap_buf[cur], B * sizeof(T));
                            cur = 1 - cur;
                            dest = evicted;
                        }
                    }
                }
            }

            for (std::size_t b = 0; b < 256; ++b)
            {
                std::size_t const start = bucket_start[b],
                                  end = bucket_start[b + 1];
                if (start == end)
                    continue;
                std::size_t const astart = (start + B_mask) & ~B_mask,
                                  w = write[b];
                bool const has_blocks = (w > astart);
                std::size_t overflow_pos = 0;
                if (has_blocks && w > n)
                {
                    HPX_ASSERT(has_overflow);
                    overflow_pos = n - (w - B);
                    if (overflow_pos > 0)
                        std::memcpy(
                            ptr + (w - B), overflow, overflow_pos * sizeof(T));
                }
                std::size_t fill = start;
                std::size_t const head_end = has_blocks ? astart : end;
                auto write_chunk = [&](T const* src, std::size_t cnt) noexcept {
                    while (cnt > 0)
                    {
                        if (fill == head_end && has_blocks)
                            fill = w;
                        std::size_t const seg_end =
                            (fill < head_end) ? head_end : end;
                        std::size_t const take =
                            (std::min) (cnt, seg_end - fill);
                        std::memcpy(ptr + fill, src, take * sizeof(T));
                        fill += take;
                        src += take;
                        cnt -= take;
                    }
                };
                if (has_blocks && w > end)
                {
                    if (std::size_t const in_end = (std::min) (w, n);
                        in_end > end)
                        write_chunk(ptr + end, in_end - end);
                    if (w > n)
                    {
                        write_chunk(overflow + overflow_pos, B - overflow_pos);
                        has_overflow = false;
                    }
                }
                if (std::size_t const rem = buf_len[b]; rem > 0)
                    write_chunk(slab + (b << B_shift), rem);
                HPX_ASSERT(fill == ((has_blocks && w >= end) ? astart : end));
            }
        }
    }    // namespace radix_detail

    ///////////////////////////////////////////////////////////////////////////
    // 1-Pass Low-Byte Counting Sort (Sequential & Parallel).
    template <typename T, bool Descending>
    inline void counting_sort_low_byte_seq(T* ptr, std::size_t n) noexcept
    {
        if (n <= 1)
            return;
        using U = typename sort_radix_key_traits<T>::unsigned_type;
        U const prefix =
            static_cast<U>(sort_lift_key<T, Descending>(ptr[0]) & ~U(0xFFu));
        std::size_t counts[256]{};
        if (n >= 2048 && n <= (std::numeric_limits<std::uint32_t>::max)())
        {
            radix_detail::hist_low_byte_4way<T, Descending>(ptr, 0, n, counts);
        }
        else
        {
            std::size_t c0[256]{}, c1[256]{}, i = 0;
            for (; i + 2 <= n; i += 2)
            {
                ++c0[static_cast<std::size_t>(
                    sort_lift_key<T, Descending>(ptr[i + 0]) & 0xFFu)];
                ++c1[static_cast<std::size_t>(
                    sort_lift_key<T, Descending>(ptr[i + 1]) & 0xFFu)];
            }
            if (i < n)
                ++c0[static_cast<std::size_t>(
                    sort_lift_key<T, Descending>(ptr[i]) & 0xFFu)];
            for (std::size_t b = 0; b < 256; ++b)
                counts[b] = c0[b] + c1[b];
        }
        T* out = ptr;
        for (std::size_t b = 0; b < 256; ++b)
        {
            std::size_t const cnt = counts[b];
            if (cnt == n)
                return;
            if (cnt != 0)
            {
                std::fill_n(out, cnt,
                    sort_unlift_key<T, Descending>(
                        static_cast<U>(prefix | static_cast<U>(b))));
                out += cnt;
            }
        }
    }

    template <typename ExPolicy, typename T, bool Descending>
    inline void counting_sort_low_byte_parallel(
        ExPolicy const& policy, T* ptr, std::size_t n, std::size_t p)
    {
        if (n <= 1)
            return;
        if (p <= 1)
        {
            counting_sort_low_byte_seq<T, Descending>(ptr, n);
            return;
        }
        using U = typename sort_radix_key_traits<T>::unsigned_type;
        U const prefix =
            static_cast<U>(sort_lift_key<T, Descending>(ptr[0]) & ~U(0xFFu));
        auto hists = ips_alloc_aligned_raw<radix_detail::hist256>(p);
        ips_flat_parallel_for(policy, p, p, [&](std::size_t t) {
            std::size_t const lo = ips_stripe_offset(n, p, t),
                              hi = ips_stripe_offset(n, p, t + 1);
            std::size_t* dst = hists[t].c;
            if (hi - lo <= (std::numeric_limits<std::uint32_t>::max)())
                radix_detail::hist_low_byte_4way<T, Descending>(
                    ptr, lo, hi, dst);
            else
            {
                std::memset(dst, 0, 256 * sizeof(std::size_t));
                for (std::size_t i = lo; i < hi; ++i)
                    ++dst[static_cast<std::size_t>(
                        sort_lift_key<T, Descending>(ptr[i]) & 0xFFu)];
            }
        });

        std::array<std::size_t, 257> bucket_begin{};
        std::size_t sum = 0;
        for (std::size_t b = 0; b < 256; ++b)
        {
            std::size_t cnt = 0;
            for (std::size_t t = 0; t < p; ++t)
                cnt += hists[t].c[b];
            if (cnt == n)
                return;
            bucket_begin[b] = sum;
            sum += cnt;
        }
        bucket_begin[256] = sum;

        constexpr std::size_t line_mask =
            ((sizeof(T) >= 64) ? 1 : (std::size_t(64) / sizeof(T))) - 1;
        ips_flat_parallel_for(policy, p, p, [&](std::size_t t) {
            std::size_t lo = (std::min) (n,
                (t == 0) ?
                    0 :
                    ((ips_stripe_offset(n, p, t) + line_mask) & ~line_mask));
            std::size_t hi = (std::min) (n,
                (t + 1 == p) ? n :
                               ((ips_stripe_offset(n, p, t + 1) + line_mask) &
                                   ~line_mask));
            if (lo >= hi)
                return;
            std::size_t b_lo = 0, b_hi = 256;
            while (b_lo < b_hi)
            {
                std::size_t const mid = b_lo + ((b_hi - b_lo) >> 1);
                if (bucket_begin[mid + 1] <= lo)
                    b_lo = mid + 1;
                else
                    b_hi = mid;
            }
            for (std::size_t b = b_lo; lo < hi && b < 256; ++b)
                if (std::size_t const seg_end =
                        (std::min) (hi, bucket_begin[b + 1]);
                    seg_end > lo)
                {
                    std::fill_n(ptr + lo, seg_end - lo,
                        sort_unlift_key<T, Descending>(
                            static_cast<U>(prefix | static_cast<U>(b))));
                    lo = seg_end;
                }
        });
    }

    ///////////////////////////////////////////////////////////////////////////
    // L1/L2-friendly Sequential Fused-Histogram LSD Radix Sort.
    template <typename T, bool Descending, typename Schedule>
    inline void lsd_radix_seq(T* data, std::size_t n)
    {
        constexpr std::size_t NP = Schedule::num_passes,
                              TB = Schedule::total_bins;
        using U = typename sort_radix_key_traits<T>::unsigned_type;
        constexpr bool hist_on_stack = (TB * sizeof(std::size_t) <= 4096);
        std::size_t stack_hist[hist_on_stack ? TB : 1];
        ips_aligned_unique_ptr<std::size_t> heap_hist =
            hist_on_stack ? nullptr : ips_alloc_aligned_raw<std::size_t>(TB);
        std::size_t* hist = hist_on_stack ? stack_hist : heap_hist.get();
        std::memset(hist, 0, TB * sizeof(std::size_t));

        if constexpr (TB <= 512)
        {
            std::size_t hist2[TB]{}, i = 0;
            [&]<std::size_t... Is>(std::index_sequence<Is...>) noexcept {
                for (; i + 2 <= n; i += 2)
                {
                    U const u0 = sort_lift_key<T, Descending>(data[i + 0]);
                    U const u1 = sort_lift_key<T, Descending>(data[i + 1]);
                    ((++hist[Schedule::bin_off[Is] +
                         sort_extract_const_digit<Schedule::shifts[Is],
                             Schedule::bits[Is]>(u0)]),
                        ...);
                    ((++hist2[Schedule::bin_off[Is] +
                         sort_extract_const_digit<Schedule::shifts[Is],
                             Schedule::bits[Is]>(u1)]),
                        ...);
                }
                if (i < n)
                {
                    U const u0 = sort_lift_key<T, Descending>(data[i]);
                    ((++hist[Schedule::bin_off[Is] +
                         sort_extract_const_digit<Schedule::shifts[Is],
                             Schedule::bits[Is]>(u0)]),
                        ...);
                }
            }(std::make_index_sequence<NP>{});
            for (std::size_t b = 0; b < TB; ++b)
                hist[b] += hist2[b];
        }
        else
        {
            [&]<std::size_t... Is>(std::index_sequence<Is...>) noexcept {
                for (std::size_t i = 0; i < n; ++i)
                {
                    U const u = sort_lift_key<T, Descending>(data[i]);
                    ((++hist[Schedule::bin_off[Is] +
                         sort_extract_const_digit<Schedule::shifts[Is],
                             Schedule::bits[Is]>(u)]),
                        ...);
                }
            }(std::make_index_sequence<NP>{});
        }

        std::size_t active[NP], num_active = 0;
        for (std::size_t p = 0; p < NP; ++p)
        {
            std::size_t const R = std::size_t(1) << Schedule::bits[p];
            std::size_t const* hp = hist + Schedule::bin_off[p];
            bool is_const = false;
            for (std::size_t b = 0; b < R; ++b)
                if (hp[b] == n)
                {
                    is_const = true;
                    break;
                }
            if (!is_const)
                active[num_active++] = p;
        }
        if (num_active == 0)
            return;

        if (num_active == 1 && Schedule::shifts[active[0]] == 0 &&
            Schedule::bits[active[0]] == 8)
        {
            U const prefix = static_cast<U>(
                sort_lift_key<T, Descending>(data[0]) & ~U(0xFFu));
            std::size_t const* hp = hist + Schedule::bin_off[active[0]];
            T* out = data;
            for (std::size_t b = 0; b < 256; ++b)
                if (std::size_t const cnt = hp[b]; cnt != 0)
                {
                    std::fill_n(out, cnt,
                        sort_unlift_key<T, Descending>(
                            static_cast<U>(prefix | static_cast<U>(b))));
                    out += cnt;
                }
            return;
        }

        constexpr std::size_t stack_cap = 2048 / sizeof(T);
        alignas(64) T stack_tmp[(stack_cap > 0) ? stack_cap : 1];
        ips_aligned_unique_ptr<T> heap_tmp =
            (n <= stack_cap) ? nullptr : ips_alloc_aligned_raw<T>(n);
        T *src = data, *dst = (n <= stack_cap) ? stack_tmp : heap_tmp.get();
        for (std::size_t ai = 0; ai < num_active; ++ai)
        {
            std::size_t const p = active[ai];
            unsigned const sh = Schedule::shifts[p], bbits = Schedule::bits[p];
            std::size_t const R = std::size_t(1) << bbits;
            std::size_t* hp = hist + Schedule::bin_off[p];
            std::size_t acc = 0;
            for (std::size_t b = 0; b < R; ++b)
            {
                std::size_t const c = hp[b];
                hp[b] = acc;
                acc += c;
            }
            if (bbits == 8)
                radix_detail::seq_lsd_scatter_pass<T, Descending, 8>(
                    src, dst, n, sh, hp);
            else if (bbits == 10)
                radix_detail::seq_lsd_scatter_pass<T, Descending, 10>(
                    src, dst, n, sh, hp);
            else
                radix_detail::seq_lsd_scatter_pass<T, Descending, 11>(
                    src, dst, n, sh, hp);
            std::swap(src, dst);
        }
        if (src != data)
            std::memcpy(data, src, n * sizeof(T));
    }

    template <typename ExPolicy, typename T, bool Descending>
    inline void seq_sort_radix_leaf(T* ptr, std::size_t n, int bits_remaining);

    ///////////////////////////////////////////////////////////////////////////
    // Iterative sequential MSD radix sort (blockwise L3/DRAM + L1/L2 cycle).
    template <typename ExPolicy, typename T, bool Descending>
    void radix_sort_seq_msd(
        T* root_ptr, std::size_t root_n, int root_bits_remaining)
    {
        using U = typename sort_radix_key_traits<T>::unsigned_type;
        struct frame
        {
            T* ptr;
            std::size_t n;
            int bits_rem;
        };
        std::vector<frame> stack{{root_ptr, root_n, root_bits_remaining}};
        stack.reserve(256);

        constexpr std::size_t blockwise_B =
            (sizeof(T) <= 4) ? 32 : ((sizeof(T) <= 8) ? 16 : 8);
        constexpr std::size_t blockwise_thresh =
            (sizeof(T) <= 4) ? 65536 : 32768;
        ips_aligned_unique_ptr<T> block_slab;

        while (!stack.empty())
        {
            auto [ptr, n, bits_rem] = stack.back();
            stack.pop_back();
            if (n <= 1 || bits_rem <= 0)
                continue;
            if (bits_rem <= 8)
            {
                counting_sort_low_byte_seq<T, Descending>(ptr, n);
                continue;
            }
            if (n <= 128)
            {
                radix_detail::sort_small_radix_leaf<ExPolicy, T, Descending>(
                    ptr, n);
                continue;
            }
            if constexpr (sizeof(T) == 4)
            {
                if (n <= 32768)
                {
                    seq_sort_radix_leaf<ExPolicy, T, Descending>(
                        ptr, n, bits_rem);
                    continue;
                }
            }
            else if constexpr (sizeof(T) == 8)
            {
                if (bits_rem <= 32 && n <= 16384)
                {
                    seq_sort_radix_leaf<ExPolicy, T, Descending>(
                        ptr, n, bits_rem);
                    continue;
                }
                if (n <= 512)
                {
                    radix_detail::pdq_sort_order<ExPolicy, T, Descending>(
                        ptr, n);
                    continue;
                }
            }
            else if constexpr (sizeof(T) == 16)
            {
                if (n <= 4096)
                {
                    radix_detail::pdq_sort_order<ExPolicy, T, Descending>(
                        ptr, n);
                    continue;
                }
            }

            if (n >= blockwise_thresh)
            {
                bool looks_sorted = true, looks_rev = true;
                for (std::size_t i = 0; i < 16; ++i)
                {
                    U const ka =
                        sort_lift_key<T, Descending>(ptr[(i * (n - 1)) / 16]);
                    U const kb = sort_lift_key<T, Descending>(
                        ptr[((i + 1) * (n - 1)) / 16]);
                    if (kb < ka)
                        looks_sorted = false;
                    if (ka < kb)
                        looks_rev = false;
                }
                if (looks_sorted || looks_rev)
                {
                    bool all_sorted = looks_sorted, all_rev = looks_rev;
                    U prev = sort_lift_key<T, Descending>(ptr[0]);
                    for (std::size_t i = 1; i < n && (all_sorted || all_rev);
                        ++i)
                    {
                        U const k = sort_lift_key<T, Descending>(ptr[i]);
                        all_sorted = all_sorted && (prev <= k);
                        all_rev = all_rev && (prev >= k);
                        prev = k;
                    }
                    if (all_sorted)
                        continue;
                    if (all_rev)
                    {
                        std::reverse(ptr, ptr + n);
                        continue;
                    }
                }
                if (!block_slab)
                    block_slab =
                        ips_alloc_aligned_raw<T>((256 + 3) * blockwise_B);
                int const shift = ((bits_rem - 1) / 8) * 8;
                std::size_t bucket_start[257], single = 256;
                U xor_diff = 0;
                radix_detail::distribute_seq_blockwise<T, Descending>(ptr, n,
                    shift, block_slab.get(), blockwise_B, bucket_start, single,
                    xor_diff);
                if (xor_diff == 0)
                    continue;
                if (single != 256)
                {
                    if (int const eff_bits = sort_bit_width_u(xor_diff);
                        eff_bits > 0)
                        stack.push_back({ptr, n, (std::min) (shift, eff_bits)});
                    continue;
                }
                if (shift <= 0)
                    continue;
                for (std::size_t b = 256; b-- > 0;)
                {
                    std::size_t const bs = bucket_start[b],
                                      bsz = bucket_start[b + 1] - bs;
                    if (bsz <= 1)
                        continue;
                    if (shift <= 8)
                        counting_sort_low_byte_seq<T, Descending>(
                            ptr + bs, bsz);
                    else if (bsz <= 128)
                        radix_detail::sort_small_radix_leaf<ExPolicy, T,
                            Descending>(ptr + bs, bsz);
                    else
                        stack.push_back({ptr + bs, bsz, shift});
                }
                continue;
            }

            int shift = ((bits_rem - 1) / 8) * 8;
            std::size_t counts[256]{};
            U const k0 = sort_lift_key<T, Descending>(ptr[0]);
            U prev = k0, xor_diff = 0;
            bool is_sorted = true, is_rev = true;
            ++counts[sort_extract_rt_masked(k0, shift, 0xFFu)];
            for (std::size_t i = 1; i < n; ++i)
            {
                U const k = sort_lift_key<T, Descending>(ptr[i]);
                xor_diff |= (k ^ k0);
                is_sorted = is_sorted && (prev <= k);
                is_rev = is_rev && (prev >= k);
                prev = k;
                ++counts[sort_extract_rt_masked(k, shift, 0xFFu)];
            }
            if (is_sorted || xor_diff == 0)
                continue;
            if (is_rev)
            {
                std::reverse(ptr, ptr + n);
                continue;
            }

            bits_rem = (std::min) (bits_rem, sort_bit_width_u(xor_diff));
            if (bits_rem <= 8)
            {
                counting_sort_low_byte_seq<T, Descending>(ptr, n);
                continue;
            }
            if (int const eff_shift = ((bits_rem - 1) / 8) * 8;
                eff_shift != shift)
            {
                shift = eff_shift;
                std::memset(counts, 0, sizeof(counts));
                for (std::size_t i = 0; i < n; ++i)
                    ++counts[sort_extract_rt_masked(
                        sort_lift_key<T, Descending>(ptr[i]), shift, 0xFFu)];
            }

            std::size_t head[256], end[256], num_active = 0, max_bkt = 0,
                                             sum = 0;
            std::uint16_t active[256];
            for (std::size_t b = 0; b < 256; ++b)
            {
                std::size_t const cnt = counts[b];
                head[b] = sum;
                sum += cnt;
                end[b] = sum;
                if (cnt != 0)
                {
                    active[num_active++] = static_cast<std::uint16_t>(b);
                    if (cnt > max_bkt)
                        max_bkt = cnt;
                }
            }
            if (max_bkt > (n - (n >> 2)) && num_active < 8)
            {
                radix_detail::pdq_sort_order<ExPolicy, T, Descending>(ptr, n);
                continue;
            }
            for (std::size_t ai = 0; ai + 1 < num_active; ++ai)
            {
                std::size_t const b = active[ai], b_end = end[b];
                while (head[b] < b_end)
                {
                    T elem = ptr[head[b]];
                    std::size_t dst = sort_extract_rt_masked(
                        sort_lift_key<T, Descending>(elem), shift, 0xFFu);
                    if (dst == b)
                    {
                        ++head[b];
                        continue;
                    }
                    do
                    {
                        std::swap(elem, ptr[head[dst]++]);
                        dst = sort_extract_rt_masked(
                            sort_lift_key<T, Descending>(elem), shift, 0xFFu);
                    } while (dst != b);
                    ptr[head[b]++] = elem;
                }
            }
            if (shift <= 0)
                continue;
            for (std::size_t ai = num_active; ai-- > 0;)
            {
                std::size_t const b = active[ai], sz = counts[b];
                if (sz <= 1)
                    continue;
                T* bptr = ptr + (end[b] - sz);
                if (shift <= 8)
                    counting_sort_low_byte_seq<T, Descending>(bptr, sz);
                else if (sz <= 128)
                    radix_detail::sort_small_radix_leaf<ExPolicy, T,
                        Descending>(bptr, sz);
                else
                    stack.push_back({bptr, sz, shift});
            }
        }
    }

    // Unified sequential radix leaf dispatcher (L2-capped LSD + blockwise MSD).
    template <typename ExPolicy, typename T, bool Descending>
    inline void seq_sort_radix_leaf(T* ptr, std::size_t n, int bits_remaining)
    {
        if (n <= 1 || bits_remaining <= 0)
            return;
        if (bits_remaining <= 8)
        {
            counting_sort_low_byte_seq<T, Descending>(ptr, n);
            return;
        }
        if constexpr (sizeof(T) == 2)
        {
            if (n <= 64)
                radix_detail::sort_small_radix_leaf<ExPolicy, T, Descending>(
                    ptr, n);
            else
                lsd_radix_seq<T, Descending,
                    radix_detail::digit_schedule<8, 8>>(ptr, n);
        }
        else if constexpr (sizeof(T) == 4)
        {
            if (n <= 128)
                radix_detail::sort_small_radix_leaf<ExPolicy, T, Descending>(
                    ptr, n);
            else if (n <= 32768)
            {
                if (bits_remaining <= 16)
                    lsd_radix_seq<T, Descending,
                        radix_detail::digit_schedule<8, 8>>(ptr, n);
                else if (bits_remaining <= 24)
                    lsd_radix_seq<T, Descending,
                        radix_detail::digit_schedule<8, 8, 8>>(ptr, n);
                else
                    lsd_radix_seq<T, Descending,
                        radix_detail::digit_schedule<8, 8, 8, 8>>(ptr, n);
            }
            else
                radix_sort_seq_msd<ExPolicy, T, Descending>(
                    ptr, n, bits_remaining);
        }
        else if constexpr (sizeof(T) == 8)
        {
            if (n <= 128)
                radix_detail::sort_small_radix_leaf<ExPolicy, T, Descending>(
                    ptr, n);
            else if (n <= 16384 && bits_remaining <= 32)
            {
                if (bits_remaining <= 16)
                    lsd_radix_seq<T, Descending,
                        radix_detail::digit_schedule<8, 8>>(ptr, n);
                else if (bits_remaining <= 24)
                    lsd_radix_seq<T, Descending,
                        radix_detail::digit_schedule<8, 8, 8>>(ptr, n);
                else
                    lsd_radix_seq<T, Descending,
                        radix_detail::digit_schedule<8, 8, 8, 8>>(ptr, n);
            }
            else if (n <= 512)
                radix_detail::pdq_sort_order<ExPolicy, T, Descending>(ptr, n);
            else
                radix_sort_seq_msd<ExPolicy, T, Descending>(
                    ptr, n, bits_remaining);
        }
        else if constexpr (sizeof(T) == 16)
        {
            if (n <= 4096)
                radix_detail::pdq_sort_order<ExPolicy, T, Descending>(ptr, n);
            else
                radix_sort_seq_msd<ExPolicy, T, Descending>(
                    ptr, n, bits_remaining);
        }
        else
            radix_detail::pdq_sort_order<ExPolicy, T, Descending>(ptr, n);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Batch-classified RadixClassifier & unified IPS^2Ra parallel engine.
    template <typename T, bool Descending>
    struct ips_radix_classifier
    {
        int shift;
        std::size_t num_b, mask;
        [[nodiscard]] std::size_t num_buckets() const noexcept
        {
            return num_b;
        }
        [[nodiscard]] HPX_FORCEINLINE std::size_t classify_one(
            T const& x) const noexcept
        {
            return sort_extract_rt_masked(
                sort_lift_key<T, Descending>(x), shift, mask);
        }
        template <typename RandomIt>
        inline void classify_batch(
            RandomIt src, std::size_t count, std::uint8_t* out) const noexcept
        {
            std::size_t i = 0;
            for (; i + 4 <= count; i += 4)
            {
                auto const u0 = sort_lift_key<T, Descending>(
                    src[static_cast<std::ptrdiff_t>(i + 0)]);
                auto const u1 = sort_lift_key<T, Descending>(
                    src[static_cast<std::ptrdiff_t>(i + 1)]);
                auto const u2 = sort_lift_key<T, Descending>(
                    src[static_cast<std::ptrdiff_t>(i + 2)]);
                auto const u3 = sort_lift_key<T, Descending>(
                    src[static_cast<std::ptrdiff_t>(i + 3)]);
                out[i + 0] = static_cast<std::uint8_t>(
                    sort_extract_rt_masked(u0, shift, mask));
                out[i + 1] = static_cast<std::uint8_t>(
                    sort_extract_rt_masked(u1, shift, mask));
                out[i + 2] = static_cast<std::uint8_t>(
                    sort_extract_rt_masked(u2, shift, mask));
                out[i + 3] = static_cast<std::uint8_t>(
                    sort_extract_rt_masked(u3, shift, mask));
            }
            for (; i < count; ++i)
                out[i] = static_cast<std::uint8_t>(sort_extract_rt_masked(
                    sort_lift_key<T, Descending>(
                        src[static_cast<std::ptrdiff_t>(i)]),
                    shift, mask));
        }
    };

    namespace radix_detail {
        template <typename ValueT, typename Proj>
        struct projected_radix_classifier
        {
            using traits =
                sort_radix_key_traits<std::decay_t<decltype(HPX_INVOKE(
                    std::declval<Proj&>(), std::declval<ValueT const&>()))>>;
            Proj& proj;
            int shift;
            [[nodiscard]] constexpr std::size_t num_buckets() const noexcept
            {
                return radix_sort_buckets;
            }
            [[nodiscard]] HPX_FORCEINLINE std::size_t classify_one(
                ValueT const& v) const
            {
                return sort_extract_rt_masked(
                    traits::lift(HPX_INVOKE(proj, v)), shift, 0xFFu);
            }
            template <typename RandomIt>
            inline void classify_batch(
                RandomIt src, std::size_t count, std::uint8_t* out) const
            {
                for (std::size_t i = 0; i < count; ++i)
                    out[i] = static_cast<std::uint8_t>(sort_extract_rt_masked(
                        traits::lift(HPX_INVOKE(
                            proj, src[static_cast<std::ptrdiff_t>(i)])),
                        shift, 0xFFu));
            }
        };

        template <typename RandomIt, typename Proj>
        void radix_sort_projected_seq(
            RandomIt root_first, std::size_t root_n, int root_shift, Proj& proj)
        {
            using T = typename std::iterator_traits<RandomIt>::value_type;
            using traits =
                sort_radix_key_traits<radix_sort_key_t<RandomIt, Proj>>;
            using U = typename traits::unsigned_type;
            auto comp = [&proj](T const& a, T const& b) {
                return traits::lift(HPX_INVOKE(proj, a)) <
                    traits::lift(HPX_INVOKE(proj, b));
            };
            struct frame
            {
                RandomIt first;
                std::size_t n;
                int shift;
            };
            std::vector<frame> stack{{root_first, root_n, root_shift}};
            std::unique_ptr<ips_distribution_buffers<T>> ips_buf;

            while (!stack.empty())
            {
                auto [first, n, shift] = stack.back();
                stack.pop_back();
                if (n < 2 || shift < 0)
                    continue;
                if (n <= 64)
                {
                    std::sort(
                        first, first + static_cast<std::ptrdiff_t>(n), comp);
                    continue;
                }

                U const k0 = traits::lift(HPX_INVOKE(proj, *first));
                U min_k = k0, max_k = k0, prev = k0;
                bool sorted = true;
                for (std::size_t i = 1; i < n; ++i)
                {
                    U const k = traits::lift(HPX_INVOKE(
                        proj, first[static_cast<std::ptrdiff_t>(i)]));
                    if (k < min_k)
                        min_k = k;
                    else if (k > max_k)
                        max_k = k;
                    sorted = sorted && (prev <= k);
                    prev = k;
                }
                if (sorted || min_k == max_k)
                    continue;
                shift = ((sort_bit_width_u(min_k ^ max_k) - 1) / 8) * 8;
                int const next_shift = shift - 8;

                if constexpr (std::is_default_constructible_v<T>)
                {
                    if (n >= radix_sort_buckets * ips_default_block_size<T>)
                    {
                        if (!ips_buf)
                            ips_buf =
                                std::make_unique<ips_distribution_buffers<T>>(
                                    radix_sort_buckets,
                                    ips_default_block_size<T>);
                        ips_distribute(
                            first, n,
                            [&proj, shift](T const& v) {
                                return sort_extract_rt_masked(
                                    traits::lift(HPX_INVOKE(proj, v)), shift,
                                    0xFFu);
                            },
                            *ips_buf);
                        if (next_shift >= 0)
                            for (std::size_t b = 256; b-- > 0;)
                                if (std::size_t const bs =
                                        ips_buf->bucket_start[b],
                                    bsz = ips_buf->bucket_start[b + 1] - bs;
                                    bsz >= 2)
                                    stack.push_back({first +
                                            static_cast<std::ptrdiff_t>(bs),
                                        bsz, next_shift});
                        continue;
                    }
                }

                std::size_t counts[256]{}, head[256], end[256], sum = 0;
                for (std::size_t i = 0; i < n; ++i)
                    ++counts[sort_extract_rt_masked(
                        traits::lift(HPX_INVOKE(
                            proj, first[static_cast<std::ptrdiff_t>(i)])),
                        shift, 0xFFu)];
                bool single = false;
                for (std::size_t b = 0; b < 256; ++b)
                {
                    if (counts[b] == n)
                        single = true;
                    head[b] = sum;
                    sum += counts[b];
                    end[b] = sum;
                }
                if (!single)
                    for (std::size_t b = 0; b < 256; ++b)
                        while (head[b] < end[b])
                        {
                            T& slot =
                                first[static_cast<std::ptrdiff_t>(head[b])];
                            std::size_t const tgt = sort_extract_rt_masked(
                                traits::lift(HPX_INVOKE(proj, slot)), shift,
                                0xFFu);
                            if (tgt == b)
                                ++head[b];
                            else
                            {
                                using std::swap;
                                swap(slot,
                                    first[static_cast<std::ptrdiff_t>(
                                        head[tgt]++)]);
                            }
                        }
                if (next_shift >= 0)
                    for (std::size_t b = 256; b-- > 0;)
                        if (counts[b] >= 2)
                            stack.push_back({first +
                                    static_cast<std::ptrdiff_t>(
                                        end[b] - counts[b]),
                                counts[b], next_shift});
            }
        }

        template <typename ExPolicy, typename RandomIt, typename Proj>
        void radix_sort_seq_dispatch(
            RandomIt first, std::size_t n, int shift, Proj& proj)
        {
            using T = typename std::iterator_traits<RandomIt>::value_type;
            if (n < 2 || shift < 0)
                return;
            if constexpr (sort_is_identity_v<Proj> &&
                std::contiguous_iterator<RandomIt> &&
                !std::is_volatile_v<
                    std::remove_reference_t<std::iter_reference_t<RandomIt>>>)
            {
                if constexpr (sizeof(T) == 1)
                    counting_sort_low_byte_seq<T, false>(
                        std::to_address(first), n);
                else
                    seq_sort_radix_leaf<ExPolicy, T, false>(
                        std::to_address(first), n, shift + 8);
            }
            else
                radix_sort_projected_seq(first, n, shift, proj);
        }

        template <typename ExPolicy, typename RandomIt, typename Proj>
        int radix_parallel_start_shift(ExPolicy& policy, RandomIt first,
            std::size_t n, Proj& proj, std::size_t chunks)
        {
            using traits =
                sort_radix_key_traits<radix_sort_key_t<RandomIt, Proj>>;
            using U = typename traits::unsigned_type;
            struct summary_t
            {
                U lo, hi, first_k, last_k;
                bool sorted;
            };
            std::vector<summary_t> parts(chunks);
            ips_flat_parallel_for(policy, chunks, chunks, [&](std::size_t i) {
                std::size_t const b = ips_stripe_offset(n, chunks, i),
                                  e = ips_stripe_offset(n, chunks, i + 1);
                U const k0 = traits::lift(
                    HPX_INVOKE(proj, first[static_cast<std::ptrdiff_t>(b)]));
                summary_t s{k0, k0, k0, k0, true};
                U prev = k0;
                for (std::size_t j = b + 1; j < e; ++j)
                {
                    U const k = traits::lift(HPX_INVOKE(
                        proj, first[static_cast<std::ptrdiff_t>(j)]));
                    if (k < s.lo)
                        s.lo = k;
                    else if (k > s.hi)
                        s.hi = k;
                    s.sorted = s.sorted && (prev <= k);
                    prev = k;
                }
                s.last_k = prev;
                parts[i] = s;
            });
            summary_t total = parts[0];
            for (std::size_t i = 1; i < chunks; ++i)
            {
                total.lo = (std::min) (total.lo, parts[i].lo);
                total.hi = (std::max) (total.hi, parts[i].hi);
                total.sorted = total.sorted && parts[i].sorted &&
                    total.last_k <= parts[i].first_k;
                total.last_k = parts[i].last_k;
            }
            return (total.sorted || total.lo == total.hi) ?
                -1 :
                ((sort_bit_width_u(total.lo ^ total.hi) - 1) / 8) * 8;
        }

        template <typename ExPolicy, typename RandomIt, typename Proj>
        void radix_sort_parallel_engine(ExPolicy& policy, RandomIt first,
            std::size_t n, int initial_shift, Proj& proj, std::size_t threads)
        {
            using T = typename std::iterator_traits<RandomIt>::value_type;
            using traits =
                sort_radix_key_traits<radix_sort_key_t<RandomIt, Proj>>;
            if (n < 2 || initial_shift < 0)
                return;

            if constexpr (!(std::is_lvalue_reference_v<
                                std::iter_reference_t<RandomIt>> &&
                              noexcept(*first) &&
                              std::is_default_constructible_v<T> &&
                              std::is_nothrow_move_constructible_v<T> &&
                              std::is_nothrow_move_assignable_v<T>) )
            {
                std::sort(first, first + static_cast<std::ptrdiff_t>(n),
                    [&proj](T const& a, T const& b) {
                        return traits::lift(HPX_INVOKE(proj, a)) <
                            traits::lift(HPX_INVOKE(proj, b));
                    });
                return;
            }
            else
            {
                constexpr bool is_direct_key = sort_is_identity_v<Proj> &&
                    std::contiguous_iterator<RandomIt> &&
                    !std::is_volatile_v<std::remove_reference_t<
                        std::iter_reference_t<RandomIt>>>;
                if constexpr (is_direct_key && sizeof(T) == 1)
                {
                    counting_sort_low_byte_parallel<std::decay_t<ExPolicy>, T,
                        false>(policy, std::to_address(first), n,
                        (std::min) (threads,
                            ips_choose_sort_cores(policy, n, 16384, 16384,
                                radix_sort_element_time<T>(1))));
                    return;
                }
                std::size_t const max_p =
                    n / (2 * radix_sort_buckets * ips_min_block_elems<T>);
                if (threads <= 1 || n < 2 * radix_sort_min_task_size ||
                    max_p < 2)
                {
                    radix_sort_seq_dispatch<hpx::parallel::detail::
                            policy_kind_no_unseq_t<ExPolicy>>(
                        first, n, initial_shift, proj);
                    return;
                }

                std::size_t const p_ws = (std::min) (threads, max_p);
                std::size_t const B_ws = ips_choose_block_size<T>(
                    n, p_ws, radix_sort_buckets, ips_max_par_block_elems<T>);
                ips_parallel_workspace<T> ws(p_ws, radix_sort_buckets, B_ws);
                std::size_t const big_thresh =
                    (std::max) (std::size_t(3) * (n / p_ws),
                        2 * radix_sort_min_task_size);

                struct range_task
                {
                    std::size_t begin, end;
                    int shift;
                };
                std::vector<range_task> big_queue{{0, n, initial_shift}},
                    leaf_queue;
                leaf_queue.reserve(512);

                while (!big_queue.empty())
                {
                    range_task task = big_queue.back();
                    big_queue.pop_back();
                    std::size_t const rn = task.end - task.begin;
                    if (rn < 2 || task.shift < 0)
                        continue;

                    std::size_t const chunks = (std::min) (p_ws,
                        (std::max) (std::size_t(1),
                            rn / radix_sort_min_task_size));
                    task.shift = radix_parallel_start_shift(policy,
                        first + static_cast<std::ptrdiff_t>(task.begin), rn,
                        proj, chunks);
                    if (task.shift < 0)
                        continue;

                    if constexpr (is_direct_key)
                    {
                        if (task.shift == 0)
                        {
                            counting_sort_low_byte_parallel<
                                std::decay_t<ExPolicy>, T, false>(policy,
                                std::to_address(first) + task.begin, rn,
                                (std::min) (threads,
                                    ips_choose_sort_cores(policy, rn, 16384,
                                        16384, radix_sort_element_time<T>(1))));
                            continue;
                        }
                    }

                    std::size_t const p_cap = (std::min) (p_ws,
                        rn /
                            (2 * radix_sort_buckets * ips_min_block_elems<T>) );
                    if (p_cap < 2 || rn < 2 * radix_sort_min_task_size)
                    {
                        leaf_queue.push_back(task);
                        continue;
                    }
                    std::size_t const B_task = ips_choose_block_size<T>(
                        rn, p_cap, radix_sort_buckets, ws.B_alloc);
                    std::size_t const p_task = (std::min) (p_cap, rn / B_task);
                    if (p_task < 2)
                    {
                        leaf_queue.push_back(task);
                        continue;
                    }

                    if constexpr (is_direct_key)
                    {
                        ips_radix_classifier<T, false> cls{task.shift,
                            radix_sort_buckets, radix_sort_bucket_mask};
                        ips_distribute_inplace_parallel(policy,
                            std::to_address(first) + task.begin, rn, p_task,
                            B_task, cls, ws);
                    }
                    else
                    {
                        projected_radix_classifier<T, Proj> cls{
                            proj, task.shift};
                        ips_distribute_inplace_parallel(policy,
                            first + static_cast<std::ptrdiff_t>(task.begin), rn,
                            p_task, B_task, cls, ws);
                    }

                    int const next_shift =
                        task.shift - radix_sort_bits_per_pass;
                    if (next_shift < 0)
                        continue;
                    for (std::size_t b = 0; b < radix_sort_buckets; ++b)
                    {
                        std::size_t const bs = task.begin + ws.bucket_start[b],
                                          be = task.begin +
                            ws.bucket_start[b + 1],
                                          bsz = be - bs;
                        if (bsz < 2)
                            continue;
                        if (bsz > big_thresh && bsz < rn)
                            big_queue.push_back({bs, be, next_shift});
                        else
                            leaf_queue.push_back({bs, be, next_shift});
                    }
                }

                if (leaf_queue.empty())
                    return;
                std::sort(leaf_queue.begin(), leaf_queue.end(),
                    [](range_task const& a, range_task const& b) noexcept {
                        return (a.end - a.begin) > (b.end - b.begin);
                    });
                std::size_t const num_leaves = leaf_queue.size(),
                                  p_leaves = (std::min) (threads, num_leaves);
                std::atomic<std::size_t> next_task{0};
                ips_flat_parallel_for(
                    policy, p_leaves, p_leaves, [&](std::size_t) {
                        for (;;)
                        {
                            std::size_t const idx = next_task.fetch_add(
                                1, std::memory_order_relaxed);
                            if (idx >= num_leaves)
                                break;
                            auto const& lt = leaf_queue[idx];
                            radix_sort_seq_dispatch<hpx::parallel::detail::
                                    policy_kind_no_unseq_t<ExPolicy>>(
                                first + static_cast<std::ptrdiff_t>(lt.begin),
                                lt.end - lt.begin, lt.shift, proj);
                        }
                    });
            }
        }
    }    // namespace radix_detail
}    // namespace hpx::parallel::detail
