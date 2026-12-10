//  Copyright (c) 2026 Arivoli Ramamoorthy
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/detail/ips_distribution.hpp
/// Flat-slab in-place blockwise distribution engine shared by IPS^2Ra (radix
/// sort) and IPS^4o (samplesort), after Axtmann, Witt, Ferizovic & Sanders,
/// "Engineering In-place (Shared-memory) Sorting Algorithms", ACM TOPC 2022.

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    template <typename T>
    inline constexpr std::size_t ips_default_block_size =
        sizeof(T) >= 2048 ? 1 : 2048 / sizeof(T);

    inline constexpr std::size_t ips_max_buckets = 256;

    [[nodiscard]] constexpr std::size_t ips_stripe_offset(
        std::size_t total, std::size_t parts, std::size_t idx) noexcept
    {
        return (total / parts) * idx + (std::min) (idx, total % parts);
    }

    template <typename T>
    struct ips_aligned_array_deleter
    {
        void operator()(T* p) const noexcept
        {
            if (p)
            {
                constexpr std::size_t align =
                    (alignof(T) > 64) ? alignof(T) : 64;
                ::operator delete[](p, std::align_val_t{align});
            }
        }
    };

    template <typename T>
    using ips_aligned_unique_ptr =
        std::unique_ptr<T[], ips_aligned_array_deleter<T>>;

    template <typename T>
    [[nodiscard]] inline ips_aligned_unique_ptr<T> ips_alloc_aligned_raw(
        std::size_t count)
    {
        static_assert(std::is_trivially_copyable_v<T> &&
            std::is_trivially_destructible_v<T>);
        constexpr std::size_t align = (alignof(T) > 64) ? alignof(T) : 64;
        std::size_t const bytes =
            (std::max) (count, std::size_t(1)) * sizeof(T);
        return ips_aligned_unique_ptr<T>(
            static_cast<T*>(::operator new[](bytes, std::align_val_t{align})));
    }

    template <typename DstIt, typename SrcIt>
    inline void ips_move_elems(DstIt dst, SrcIt src, std::size_t cnt)
    {
        if (cnt == 0)
            return;
        using T = std::iter_value_t<DstIt>;
        if constexpr (std::contiguous_iterator<DstIt> &&
            std::contiguous_iterator<SrcIt> &&
            std::is_trivially_copyable_v<T> &&
            !std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<DstIt>>> &&
            !std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<SrcIt>>>)
        {
            std::memcpy(
                std::to_address(dst), std::to_address(src), cnt * sizeof(T));
        }
        else
        {
            std::move(src, src + static_cast<std::ptrdiff_t>(cnt), dst);
        }
    }

    template <typename T>
    inline constexpr std::size_t ips_min_block_elems = (sizeof(T) >= 32) ? 1 :
        (sizeof(T) >= 16)                                                ? 2 :
        (sizeof(T) >= 8)                                                 ? 4 :
        (sizeof(T) >= 4)                                                 ? 8 :
        (sizeof(T) >= 2)                                                 ? 16 :
                                                                           32;

    template <typename T>
    inline constexpr std::size_t ips_max_par_block_elems =
        (sizeof(T) >= 2048) ? 1 :
        (sizeof(T) >= 1024) ? 2 :
        (sizeof(T) >= 512)  ? 4 :
        (sizeof(T) >= 256)  ? 8 :
        (sizeof(T) >= 128)  ? 16 :
        (sizeof(T) >= 64)   ? 32 :
        (sizeof(T) >= 32)   ? 64 :
        (sizeof(T) >= 16)   ? 128 :
        (sizeof(T) >= 8)    ? 256 :
        (sizeof(T) >= 4)    ? 512 :
                              1024;

    template <typename T>
    [[nodiscard]] inline std::size_t ips_choose_block_size(
        std::size_t n, std::size_t p, std::size_t K, std::size_t max_B) noexcept
    {
        std::size_t B = (std::min) (ips_min_block_elems<T>, max_B);
        while ((B << 1) <= max_B && (p * K * (B << 1)) <= (n >> 2))
            B <<= 1;
        while ((n / B) + 2 >= (std::uint64_t(1) << 31) && (B << 1) <= max_B)
            B <<= 1;
        return B;
    }

    // Whether the executor parameters of a policy choose the cores of a loop
    // from its run time (task_size_chunk_size, and default_parameters with
    // HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS). Others don't use a run time:
    // asked with one, they return all cores of the executor.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr bool ips_parameters_use_time_v =
        hpx::execution::experimental::extract_uses_task_size_v<std::decay_t<
            decltype(std::declval<ExPolicy const&>().parameters())>>;

    // The number of cores to sort n elements on. With the run time of
    // sorting one element on one core (see sort_tuning::element_sort_time)
    // and parameters that use it (ips_parameters_use_time_v), the parameters
    // choose them from the run time of the whole sort (see
    // task_size_chunk_size::processing_units_count). Otherwise sorts of up to
    // seq_threshold elements run on one core and larger ones get a core for
    // each min_per_core elements.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    [[nodiscard]] inline std::size_t ips_choose_sort_cores(
        ExPolicy const& policy, std::size_t n, std::size_t min_per_core,
        std::size_t seq_threshold,
        hpx::chrono::steady_duration const& element_time =
            hpx::chrono::null_duration)
    {
        if (ips_parameters_use_time_v<ExPolicy> && element_time)
        {
            std::size_t const cores =
                hpx::execution::experimental::processing_units_count(
                    policy.parameters(), policy.executor(), element_time, n);
            return (std::max) (cores, std::size_t(1));
        }
        if (n <= seq_threshold)
            return 1;
        std::size_t const max_cores =
            hpx::execution::experimental::processing_units_count(
                policy.parameters(), policy.executor(),
                hpx::chrono::null_duration, n);
        if (max_cores <= 1)
            return 1;
        // An executor whose smallest worthwhile chunk takes longer than this
        // (its configured or measured min_chunk_time) has expensive tasks:
        // give each core twice as many elements then.
        constexpr std::chrono::nanoseconds expensive_chunk_time(5000);
        auto const costs =
            hpx::execution::experimental::get_chunking_costs(policy.executor());
        std::size_t const eff_per_core =
            (costs.min_chunk_time > expensive_chunk_time) ? (min_per_core * 2) :
                                                            min_per_core;
        std::size_t const desired = n / eff_per_core;
        return (desired <= 1) ? 1 : (std::min) (max_cores, desired);
    }

    template <typename ExPolicy, typename F>
    inline void ips_flat_parallel_for(ExPolicy const& policy,
        std::size_t num_cores, std::size_t count, F&& fn)
    {
        if (num_cores <= 1 || count <= 1)
        {
            for (std::size_t i = 0; i < count; ++i)
                fn(i);
            return;
        }
        auto const& base_exec = policy.executor();
        using exec_t = std::decay_t<decltype(base_exec)>;
        if constexpr (hpx::execution::experimental::has_query_v<exec_t const&,
                          hpx::execution::experimental::
                              with_processing_units_count_t,
                          std::size_t>)
        {
            auto exec =
                hpx::execution::experimental::with_processing_units_count(
                    base_exec, num_cores);
            execution::bulk_sync_execute(
                exec, HPX_FORWARD(F, fn), hpx::util::counting_shape(count));
        }
        else
        {
            execution::bulk_sync_execute(base_exec, HPX_FORWARD(F, fn),
                hpx::util::counting_shape(count));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Lock-free packed bucket pointers (upper 32b write, lower 32b read-end).
    // seq_cst Dekker ordering between `reading` and `wr` ensures race-free
    // wait_for_readers on weakly-ordered architectures (ARM64/POWER/x86).
    struct ips_bucket_pointers
    {
        static constexpr std::uint64_t read_mask = 0xffff'ffffull;

        void set(std::uint64_t write_blk, std::uint64_t read_end_blk) noexcept
        {
            HPX_ASSERT(write_blk <= read_mask && read_end_blk <= read_mask);
            wr.store(
                (write_blk << 32) | read_end_blk, std::memory_order_relaxed);
            reading.store(0, std::memory_order_relaxed);
        }

        bool try_claim_read(std::uint64_t& block) noexcept
        {
            reading.fetch_add(1, std::memory_order_seq_cst);
            std::uint64_t v = wr.load(std::memory_order_seq_cst);
            for (;;)
            {
                std::uint64_t const end_blk = v & read_mask;
                if (end_blk <= (v >> 32))
                {
                    reading.fetch_sub(1, std::memory_order_release);
                    return false;
                }
                if (wr.compare_exchange_weak(v, v - 1,
                        std::memory_order_acq_rel, std::memory_order_acquire))
                {
                    block = end_blk - 1;
                    return true;
                }
            }
        }

        void done_reading() noexcept
        {
            reading.fetch_sub(1, std::memory_order_release);
        }

        std::pair<std::uint64_t, bool> claim_write() noexcept
        {
            std::uint64_t const v =
                wr.fetch_add(std::uint64_t(1) << 32, std::memory_order_seq_cst);
            std::uint64_t const w = v >> 32;
            return {w, w >= (v & read_mask)};
        }

        void wait_for_readers() const noexcept
        {
            for (int k = 0; reading.load(std::memory_order_seq_cst) != 0; ++k)
            {
                if (k >= 64)
                {
                    hpx::execution_base::this_thread::yield(
                        "hpx::parallel::detail::ips_bucket_pointers::wait_for_"
                        "readers");
                    k = 0;
                }
            }
        }

        std::uint64_t write_block() const noexcept
        {
            return wr.load(std::memory_order_relaxed) >> 32;
        }
        std::uint64_t read_end() const noexcept
        {
            return wr.load(std::memory_order_relaxed) & read_mask;
        }

        std::atomic<std::uint64_t> wr{0};
        std::atomic<std::uint32_t> reading{0};
    };

    // Per-worker bookkeeping. Padded to whole cache lines (no alignas, see
    // AGENTS.md); the array of these is allocated cache-line aligned.
    struct ips_worker_meta_data
    {
        std::size_t counts[ips_max_buckets];
        std::uint16_t buf_len[ips_max_buckets];
        std::size_t stripe_begin_blk;
        std::size_t stripe_end_blk;
        std::size_t stripe_full_end_blk;
    };
    using ips_worker_meta =
        hpx::util::cache_aligned_data_derived<ips_worker_meta_data>;

    // Single reusable O(p * K * B) flat workspace slab (4 KiB page-aligned for
    // large slabs to isolate NUMA first-touch; 64 B aligned for small slabs).
    template <typename T>
    struct ips_parallel_workspace
    {
        static constexpr bool is_trivial = std::is_trivially_copyable_v<T> &&
            std::is_trivially_destructible_v<T>;

        std::size_t p_alloc = 0, K_alloc = 0, B_alloc = 0;
        std::size_t worker_stride = 0, spill_offset = 0, overflow_offset = 0;

        ips_aligned_unique_ptr<T> raw_slab;
        std::vector<T> obj_slab;
        ips_aligned_unique_ptr<ips_worker_meta> meta;
        std::unique_ptr<hpx::util::cache_aligned_data<ips_bucket_pointers>[]>
            bucket_ptrs;

        std::size_t bucket_start[ips_max_buckets + 1]{};
        std::size_t bucket_write[ips_max_buckets]{};
        std::size_t spill_len[ips_max_buckets]{};

        ips_parallel_workspace(
            std::size_t max_workers, std::size_t max_K, std::size_t max_B)
          : p_alloc(max_workers)
          , K_alloc(max_K)
          , B_alloc(max_B)
        {
            HPX_ASSERT(p_alloc > 0 && K_alloc > 0 && B_alloc > 0);
            std::size_t const per_worker_raw = (K_alloc + 2) * B_alloc;
            std::size_t const align_bytes =
                (p_alloc * per_worker_raw * sizeof(T) >=
                    (std::size_t(2) << 20)) ?
                4096 :
                64;
            std::size_t const align_elems =
                (sizeof(T) >= align_bytes) ? 1 : (align_bytes / sizeof(T));

            worker_stride = ((per_worker_raw + align_elems - 1) / align_elems) *
                align_elems;
            spill_offset = p_alloc * worker_stride;
            std::size_t const spill_raw = K_alloc * B_alloc;
            overflow_offset = spill_offset +
                ((spill_raw + align_elems - 1) / align_elems) * align_elems;
            std::size_t const total_elems = overflow_offset + B_alloc;

            if constexpr (is_trivial)
                raw_slab = ips_alloc_aligned_raw<T>(total_elems);
            else
                obj_slab.resize(total_elems);

            meta = ips_alloc_aligned_raw<ips_worker_meta>(p_alloc);
            bucket_ptrs.reset(new hpx::util::cache_aligned_data<
                ips_bucket_pointers>[K_alloc]);
        }

        [[nodiscard]] T* slab_data() noexcept
        {
            if constexpr (is_trivial)
                return raw_slab.get();
            else
                return obj_slab.data();
        }
        [[nodiscard]] T* worker_buckets(std::size_t t) noexcept
        {
            return slab_data() + t * worker_stride;
        }
        [[nodiscard]] T* worker_swap0(std::size_t t) noexcept
        {
            return slab_data() + t * worker_stride + K_alloc * B_alloc;
        }
        [[nodiscard]] T* worker_swap1(std::size_t t) noexcept
        {
            return slab_data() + t * worker_stride + (K_alloc + 1) * B_alloc;
        }
        [[nodiscard]] T* spill_base() noexcept
        {
            return slab_data() + spill_offset;
        }
        [[nodiscard]] T* overflow_buf() noexcept
        {
            return slab_data() + overflow_offset;
        }
        [[nodiscard]] ips_bucket_pointers& bucket_ptr(std::size_t b) noexcept
        {
            return bucket_ptrs[b].data_;
        }
    };

    namespace ips {

        struct read_claim_guard
        {
            ips_bucket_pointers& ptrs;
            ~read_claim_guard() noexcept
            {
                ptrs.done_reading();
            }
        };

        template <bool Pow2>
        struct block_ops
        {
            std::size_t B;
            HPX_FORCEINLINE std::size_t mul(std::size_t x) const noexcept
            {
                return x * B;
            }
            HPX_FORCEINLINE std::size_t div(std::size_t x) const noexcept
            {
                return x / B;
            }
            HPX_FORCEINLINE std::size_t align_up_blk(
                std::size_t x) const noexcept
            {
                return (x + B - 1) / B;
            }
        };

        template <>
        struct block_ops<true>
        {
            std::size_t shift, mask;
            explicit block_ops(std::size_t B) noexcept
              : shift(static_cast<std::size_t>(std::countr_zero(B)))
              , mask(B - 1)
            {
            }
            HPX_FORCEINLINE std::size_t mul(std::size_t x) const noexcept
            {
                return x << shift;
            }
            HPX_FORCEINLINE std::size_t div(std::size_t x) const noexcept
            {
                return x >> shift;
            }
            HPX_FORCEINLINE std::size_t align_up_blk(
                std::size_t x) const noexcept
            {
                return (x + mask) >> shift;
            }
        };

        template <typename Classifier>
        struct fn_classifier
        {
            Classifier& fn;
            std::size_t K;
            [[nodiscard]] std::size_t num_buckets() const noexcept
            {
                return K;
            }
            template <typename T>
            [[nodiscard]] std::size_t classify_one(T const& x) const
            {
                return fn(x);
            }
            template <typename RandomIt>
            void classify_batch(
                RandomIt src, std::size_t count, std::uint8_t* out) const
            {
                for (std::size_t i = 0; i < count; ++i)
                    out[i] = static_cast<std::uint8_t>(
                        fn(src[static_cast<std::ptrdiff_t>(i)]));
            }
        };

        // Core 5-phase flat-slab in-place distribution engine.
        template <bool Pow2Block, typename Run, typename RandomIt,
            typename Classifier>
        void distribute_inplace_core(Run&& run, RandomIt ptr, std::size_t n,
            std::size_t p, std::size_t B, Classifier const& classifier,
            ips_parallel_workspace<std::iter_value_t<RandomIt>>& ws)
        {
            using T = std::iter_value_t<RandomIt>;
            std::size_t const K = classifier.num_buckets();
            HPX_ASSERT(K > 0 && K <= ws.K_alloc && K <= ips_max_buckets);
            HPX_ASSERT(B > 0 && B <= ws.B_alloc && B <= 65535);
            HPX_ASSERT(!Pow2Block || std::has_single_bit(B));
            HPX_ASSERT(p > 0 && p <= ws.p_alloc);

            if (n == 0)
            {
                std::fill_n(ws.bucket_start, K + 1, std::size_t(0));
                return;
            }

            block_ops<Pow2Block> const ops(B);
            std::size_t const num_blocks = ops.div(n);
            HPX_ASSERT(num_blocks + 1 < ips_bucket_pointers::read_mask);

            ips_worker_meta* meta = ws.meta.get();
            for (std::size_t t = 0; t < p; ++t)
            {
                meta[t].stripe_begin_blk = ips_stripe_offset(num_blocks, p, t);
                meta[t].stripe_end_blk =
                    ips_stripe_offset(num_blocks, p, t + 1);
            }

            // Phase 1: Stripe-local 64-element batch classification & full-block flushes.
            run(p, [&](std::size_t t) {
                ips_worker_meta& m = meta[t];
                std::memset(m.counts, 0, K * sizeof(std::size_t));
                std::memset(m.buf_len, 0, K * sizeof(std::uint16_t));

                T* my_bufs = ws.worker_buckets(t);
                std::size_t const begin_elem = ops.mul(m.stripe_begin_blk);
                std::size_t const end_elem =
                    (t + 1 == p) ? n : ops.mul(m.stripe_end_blk);
                std::size_t write_pos = begin_elem;

                constexpr std::size_t batch_cap = 64;
                std::uint8_t bucket_ids[batch_cap];

                for (std::size_t pos = begin_elem; pos < end_elem;
                    pos += batch_cap)
                {
                    std::size_t const cnt =
                        (std::min) (batch_cap, end_elem - pos);
                    RandomIt const batch_src =
                        ptr + static_cast<std::ptrdiff_t>(pos);
                    classifier.classify_batch(batch_src, cnt, bucket_ids);

                    for (std::size_t j = 0; j < cnt; ++j)
                    {
                        std::size_t const b = bucket_ids[j];
                        ++m.counts[b];
                        std::uint16_t len = m.buf_len[b];
                        T* dst = my_bufs + ops.mul(b);
                        dst[len++] =
                            HPX_MOVE(batch_src[static_cast<std::ptrdiff_t>(j)]);
                        if (len == B) [[unlikely]]
                        {
                            ips_move_elems(
                                ptr + static_cast<std::ptrdiff_t>(write_pos),
                                dst, B);
                            write_pos += B;
                            len = 0;
                        }
                        m.buf_len[b] = len;
                    }
                }
                m.stripe_full_end_blk = ops.div(write_pos);
            });

            // Phase 2: Global bucket boundaries.
            std::size_t single = K, sum = 0;
            for (std::size_t b = 0; b < K; ++b)
            {
                std::size_t cnt = 0;
                for (std::size_t t = 0; t < p; ++t)
                    cnt += meta[t].counts[b];
                if (cnt == n)
                    single = b;
                ws.bucket_start[b] = sum;
                sum += cnt;
            }
            ws.bucket_start[K] = sum;

            // Phase 3: O(stripes + empty_blocks) parallel interval compaction.
            std::size_t const p_bkt = (std::min) (p, K);
            run(p_bkt, [&](std::size_t t) {
                for (std::size_t b = t; b < K; b += p_bkt)
                {
                    std::size_t const first_blk =
                        ops.align_up_blk(ws.bucket_start[b]);
                    std::size_t const end_blk =
                        ops.align_up_blk(ws.bucket_start[b + 1]);
                    if (first_blk >= end_blk)
                    {
                        ws.bucket_ptr(b).set(first_blk, first_blk);
                        continue;
                    }

                    std::size_t lo_s = 0, hi_s = p;
                    while (lo_s < hi_s)
                    {
                        std::size_t const mid_s = lo_s + ((hi_s - lo_s) >> 1);
                        if (meta[mid_s].stripe_end_blk <= first_blk)
                            lo_s = mid_s + 1;
                        else
                            hi_s = mid_s;
                    }
                    std::size_t const s0 = lo_s;

                    std::size_t full = 0;
                    for (std::size_t s = s0;
                        s < p && meta[s].stripe_begin_blk < end_blk; ++s)
                    {
                        std::size_t const a =
                            (std::max) (first_blk, meta[s].stripe_begin_blk);
                        std::size_t const c =
                            (std::min) (end_blk, meta[s].stripe_full_end_blk);
                        if (a < c)
                            full += (c - a);
                    }

                    std::size_t const mid_blk = first_blk + full;
                    if (full > 0 && mid_blk < end_blk)
                    {
                        std::size_t sl = s0, l_pos = 0, l_end = 0;
                        std::size_t sr = s0, r_pos = 0, r_end = 0;
                        while (sr < p && meta[sr].stripe_end_blk <= mid_blk)
                            ++sr;

                        for (;;)
                        {
                            while (l_pos == l_end && sl < p &&
                                meta[sl].stripe_begin_blk < mid_blk)
                            {
                                std::size_t const a = (std::max) (first_blk,
                                    meta[sl].stripe_full_end_blk);
                                std::size_t const c = (std::min) (mid_blk,
                                    meta[sl].stripe_end_blk);
                                ++sl;
                                if (a < c)
                                {
                                    l_pos = a;
                                    l_end = c;
                                }
                            }
                            if (l_pos == l_end)
                                break;

                            while (r_pos == r_end && sr < p)
                            {
                                std::size_t const a = (std::max) (mid_blk,
                                    meta[sr].stripe_begin_blk);
                                std::size_t const c = (std::min) (end_blk,
                                    meta[sr].stripe_full_end_blk);
                                ++sr;
                                if (a < c)
                                {
                                    r_pos = a;
                                    r_end = c;
                                }
                            }
                            if (r_pos == r_end)
                                break;

                            std::size_t const move_blks =
                                (std::min) (l_end - l_pos, r_end - r_pos);
                            ips_move_elems(ptr +
                                    static_cast<std::ptrdiff_t>(ops.mul(l_pos)),
                                ptr +
                                    static_cast<std::ptrdiff_t>(ops.mul(r_pos)),
                                ops.mul(move_blks));
                            l_pos += move_blks;
                            r_pos += move_blks;
                        }
                    }
                    ws.bucket_ptr(b).set(first_blk, mid_blk);
                }
            });

            // Phase 4: Lock-free parallel block permutation.
            if (single == K)
            {
                run(p, [&](std::size_t t) {
                    T* swap_buf[2] = {ws.worker_swap0(t), ws.worker_swap1(t)};
                    std::size_t const start_bucket = (t * K) / p;

                    for (std::size_t step = 0; step < K; ++step)
                    {
                        std::size_t src = start_bucket + step;
                        if (src >= K)
                            src -= K;

                        std::uint64_t r = 0;
                        while (ws.bucket_ptr(src).try_claim_read(r))
                        {
                            int cur = 0;
                            {
                                read_claim_guard guard{ws.bucket_ptr(src)};
                                ips_move_elems(swap_buf[cur],
                                    ptr +
                                        static_cast<std::ptrdiff_t>(ops.mul(
                                            static_cast<std::size_t>(r))),
                                    B);
                            }
                            std::size_t dest =
                                classifier.classify_one(swap_buf[cur][0]);

                            for (;;)
                            {
                                auto& dptr = ws.bucket_ptr(dest);
                                auto const [w, is_free] = dptr.claim_write();
                                std::size_t const pos =
                                    ops.mul(static_cast<std::size_t>(w));

                                if (is_free)
                                {
                                    dptr.wait_for_readers();
                                    if (pos + B > n)
                                        ips_move_elems(ws.overflow_buf(),
                                            swap_buf[cur], B);
                                    else
                                        ips_move_elems(ptr +
                                                static_cast<std::ptrdiff_t>(
                                                    pos),
                                            swap_buf[cur], B);
                                    break;
                                }

                                std::size_t const evicted =
                                    classifier.classify_one(
                                        ptr[static_cast<std::ptrdiff_t>(pos)]);
                                if (evicted == dest)
                                    continue;

                                ips_move_elems(swap_buf[1 - cur],
                                    ptr + static_cast<std::ptrdiff_t>(pos), B);
                                ips_move_elems(
                                    ptr + static_cast<std::ptrdiff_t>(pos),
                                    swap_buf[cur], B);
                                cur = 1 - cur;
                                dest = evicted;
                            }
                        }
                    }
                });
                for (std::size_t b = 0; b < K; ++b)
                    ws.bucket_write[b] = ops.mul(static_cast<std::size_t>(
                        ws.bucket_ptr(b).write_block()));
            }
            else
            {
                for (std::size_t b = 0; b < K; ++b)
                    ws.bucket_write[b] = ops.mul(static_cast<std::size_t>(
                        (b == single) ? ws.bucket_ptr(b).read_end() :
                                        ws.bucket_ptr(b).write_block()));
            }

            // Phase 5a: Parallel spill collection.
            T* spill_all = ws.spill_base();
            run(p_bkt, [&](std::size_t t) {
                for (std::size_t b = t; b < K; b += p_bkt)
                {
                    std::size_t const start = ws.bucket_start[b];
                    std::size_t const end = ws.bucket_start[b + 1];
                    std::size_t const astart = ops.mul(ops.align_up_blk(start));
                    std::size_t const w = ws.bucket_write[b];
                    ws.spill_len[b] = 0;
                    if (w <= astart || w <= end)
                        continue;

                    T* sp = spill_all + ops.mul(b);
                    if (w <= n)
                    {
                        std::size_t const cnt = w - end;
                        ips_move_elems(
                            sp, ptr + static_cast<std::ptrdiff_t>(end), cnt);
                        ws.spill_len[b] = cnt;
                    }
                    else
                    {
                        std::size_t const own = end - (w - B);
                        if (own > 0)
                            ips_move_elems(
                                ptr + static_cast<std::ptrdiff_t>(w - B),
                                ws.overflow_buf(), own);
                        std::size_t const sp_cnt = B - own;
                        ips_move_elems(sp, ws.overflow_buf() + own, sp_cnt);
                        ws.spill_len[b] = sp_cnt;
                    }
                }
            });

            // Phase 5b: Parallel bucket head/tail fill.
            run(p_bkt, [&](std::size_t t) {
                for (std::size_t b = t; b < K; b += p_bkt)
                {
                    std::size_t const start = ws.bucket_start[b];
                    std::size_t const end = ws.bucket_start[b + 1];
                    if (start == end)
                        continue;

                    std::size_t const astart = ops.mul(ops.align_up_blk(start));
                    std::size_t const w = ws.bucket_write[b];
                    bool const has_blocks = (w > astart);
                    std::size_t fill_pos = start;
                    std::size_t const head_end = has_blocks ? astart : end;

                    auto write_chunk = [&](T* src, std::size_t cnt) {
                        while (cnt > 0)
                        {
                            if (fill_pos == head_end && has_blocks)
                                fill_pos = w;
                            std::size_t const seg_end =
                                (fill_pos < head_end) ? head_end : end;
                            std::size_t const take =
                                (std::min) (cnt, seg_end - fill_pos);
                            ips_move_elems(
                                ptr + static_cast<std::ptrdiff_t>(fill_pos),
                                src, take);
                            fill_pos += take;
                            src += take;
                            cnt -= take;
                        }
                    };

                    if (ws.spill_len[b] > 0)
                        write_chunk(spill_all + ops.mul(b), ws.spill_len[b]);
                    for (std::size_t worker = 0; worker < p; ++worker)
                    {
                        std::size_t const cnt = meta[worker].buf_len[b];
                        if (cnt > 0)
                            write_chunk(
                                ws.worker_buckets(worker) + ops.mul(b), cnt);
                    }
                }
            });
        }
    }    // namespace ips

    ///////////////////////////////////////////////////////////////////////////
    // Primary flat-slab parallel in-place distribution entry point.
    template <typename ExPolicy, typename RandomIt, typename Classifier>
    void ips_distribute_inplace_parallel(ExPolicy const& policy, RandomIt ptr,
        std::size_t n, std::size_t p, std::size_t B,
        Classifier const& classifier,
        ips_parallel_workspace<std::iter_value_t<RandomIt>>& ws)
    {
        auto run = [&policy](std::size_t count, auto&& fn) {
            ips_flat_parallel_for(
                policy, count, count, HPX_FORWARD(decltype(fn), fn));
        };
        ips::distribute_inplace_core<true>(run, ptr, n, p, B, classifier, ws);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Distribution with a classification function object instead of a
    // classifier, sequentially (ips_distribute) or with a caller-provided
    // runner for the parallel phases (ips_distribute_parallel); the block size
    // can be any value >= 1. bucket_start holds the bucket boundaries after
    // the call.
    HPX_CXX_CORE_EXPORT template <typename T>
    struct ips_distribution_buffers
    {
        ips_distribution_buffers(std::size_t num_buckets, std::size_t block,
            std::size_t num_threads = 1)
          : block_size(block)
          , threads(num_threads)
          , buckets(num_buckets)
          , ws(num_threads, num_buckets, block)
          , bucket_start(num_buckets + 1)
        {
        }

        std::size_t num_buckets() const noexcept
        {
            return buckets;
        }

        std::size_t block_size;
        std::size_t threads;
        std::size_t buckets;
        ips_parallel_workspace<T> ws;
        std::vector<std::size_t> bucket_start;
    };

    HPX_CXX_CORE_EXPORT template <typename RandomIt, typename T,
        typename Classifier, typename Run>
    void ips_distribute_parallel(RandomIt first, std::size_t n,
        Classifier&& classify, ips_distribution_buffers<T>& buf, Run&& run)
    {
        ips::fn_classifier<std::remove_reference_t<Classifier>> cls{
            classify, buf.num_buckets()};
        if (std::has_single_bit(buf.block_size))
        {
            ips::distribute_inplace_core<true>(
                run, first, n, buf.threads, buf.block_size, cls, buf.ws);
        }
        else
        {
            ips::distribute_inplace_core<false>(
                run, first, n, buf.threads, buf.block_size, cls, buf.ws);
        }
        std::copy_n(buf.ws.bucket_start, buf.num_buckets() + 1,
            buf.bucket_start.begin());
    }

    HPX_CXX_CORE_EXPORT template <typename RandomIt, typename T,
        typename Classifier>
    void ips_distribute(RandomIt first, std::size_t n, Classifier&& classify,
        ips_distribution_buffers<T>& buf)
    {
        HPX_ASSERT(buf.threads == 1);
        auto seq_run = [](std::size_t count, auto&& fn) {
            for (std::size_t i = 0; i != count; ++i)
                fn(i);
        };
        ips_distribute_parallel(
            first, n, HPX_FORWARD(Classifier, classify), buf, seq_run);
    }
}    // namespace hpx::parallel::detail
