//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks that the parallel algorithms chunk a loop whose body was given a
// time (timed_task) by that time: task_size_chunk_size gets the run time of
// an element in picoseconds, so a body of 0.25 ns runs a loop on a quarter of
// the cores a nano body (1 ns) would, and one of 0.75 ns on three quarters. The
// parameters record the cores and the chunk size the partitioner reports
// (collect_execution_parameters). The test runs on 4 worker threads, with a
// minimal chunk time of 1 us and one chunk per core: a core is given 1000
// nano iterations.
//
// The builtin arithmetic function objects and the algorithms that call no
// function get the run time of the bytes they read and write per element, at
// copy_bytes_per_ns (16 by default, so a double moved costs 0.5 ns): copy and
// negate 16 bytes (0.5 ns), adding two doubles into a third 24 bytes
// (0.75 ns), fill with memset 8 bytes (0.25 ns).

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

using namespace std::chrono_literals;
using hpx::chrono::picoseconds;

namespace {

    struct recorded
    {
        std::size_t cores = 0;
        std::size_t max_chunks = 0;
        std::size_t chunk_size = 0;
    };

    struct recording_parameters
      : hpx::execution::experimental::task_size_chunk_size
    {
        explicit recording_parameters(recorded* out,
            hpx::chrono::steady_duration const& min_chunk_time = 1us,
            std::size_t const chunks_per_core = 1) noexcept
          : task_size_chunk_size(min_chunk_time, chunks_per_core)
          , out_(out)
        {
        }

        template <typename Executor>
        void collect_execution_parameters(Executor&&, std::size_t,
            std::size_t const cores, std::size_t const max_chunks,
            std::size_t const chunk_size) const noexcept
        {
            out_->cores = cores;
            out_->max_chunks = max_chunks;
            out_->chunk_size = chunk_size;
        }

        recorded* out_;
    };
}    // namespace

template <>
struct hpx::execution::experimental::is_executor_parameters<
    recording_parameters> : std::true_type
{
};

namespace {

    constexpr std::size_t count = 4000;

    // The policy of the checks: par on the parallel executor, whose
    // chunking the checks describe. par runs on another executor by default,
    // whose cost of starting a loop runs these short loops on the calling
    // thread.
    auto recording_policy(recorded& result)
    {
        return hpx::execution::par.on(hpx::execution::parallel_executor())
            .with(recording_parameters(&result));
    }

    // The split of the loop for the given cores (on 4 workers) and the
    // minimal iterations of a chunk (1 us of them), on the workers this run
    // has: a CI runner may give the test fewer than 4. One core runs the
    // loop as one chunk, more get chunks of at least min_iterations.
    void check_result(recorded const& result, std::size_t const cores,
        std::size_t const min_iterations)
    {
        std::size_t const available = (std::max) (std::size_t(1),
            hpx::execution::experimental::processing_units_count(
                hpx::execution::parallel_executor()));
        std::size_t const expected_cores = (std::min) (cores, available);
        std::size_t const expected_chunk = expected_cores <= 1 ?
            count :
            (std::max) ((count + expected_cores - 1) / expected_cores,
                min_iterations);

        HPX_TEST_EQ(result.cores, expected_cores);
        HPX_TEST_EQ(result.chunk_size, expected_chunk);
    }

    template <typename Run>
    void check_cores(
        Run&& run, std::size_t const cores, std::size_t const min_iterations)
    {
        std::vector<double> v(count, 0.0);
        recorded result;
        auto policy = recording_policy(result);
        run(policy, v);

        check_result(result, cores, min_iterations);

        std::size_t wrong = 0;
        for (double const d : v)
        {
            wrong += d != 1.0 ? 1 : 0;
        }
        HPX_TEST_EQ(wrong, std::size_t(0));
    }

    // the cores and the chunk size the partitioner reports for run
    template <typename Run>
    void check_split(
        Run&& run, std::size_t const cores, std::size_t const min_iterations)
    {
        recorded result;
        auto policy = recording_policy(result);
        run(policy);

        check_result(result, cores, min_iterations);
    }

    void test_byte_rates()
    {
        std::vector<double> a(count, 1.0), b(count, 2.0), c(count, 0.0);

        // adding two doubles into a third: 24 bytes, 0.75 ns
        check_split(
            [&](auto& policy) {
                hpx::transform(policy, a.begin(), a.end(), b.begin(), c.begin(),
                    std::plus<>());
            },
            3, 1334);
        HPX_TEST_EQ(c[count - 1], 3.0);

        // a negation and a copy of a double: 16 bytes, 0.5 ns
        check_split(
            [&](auto& policy) {
                hpx::transform(
                    policy, a.begin(), a.end(), c.begin(), std::negate<>());
            },
            2, 2000);
        check_split(
            [&](auto& policy) {
                hpx::copy(policy, a.begin(), a.end(), c.begin());
            },
            2, 2000);

        // the first step of a scan reads a double and writes one: 16 bytes,
        // 0.5 ns, but each add waits for the one before it, a floating-point
        // add in a chain takes a nano call (iteration_factors::scan_chain):
        // 1 ns, 4 cores of 1000 (with an initial value, so that all elements
        // are chunked)
        check_split(
            [&](auto& policy) {
                hpx::inclusive_scan(
                    policy, a.begin(), a.end(), c.begin(), std::plus<>(), 0.0);
            },
            4, 1000);
        HPX_TEST_EQ(c[count - 1], static_cast<double>(count));

        // fill writes 8 bytes with memset, 0.25 ns
        check_split(
            [&](auto& policy) { hpx::fill(policy, c.begin(), c.end(), 0.0); },
            1, 4000);
        HPX_TEST_EQ(c[0], 0.0);

        // a value memset can't store is stored element-wise, as copy copies
        // the elements it can't copy with memmove: a nano call per element
        // (1 ns), 4 cores of 1000; a nano call per pack where the datapar
        // kernel stores it (see datapar_fill_applies), 4 / lanes cores
#if defined(HPX_HAVE_DATAPAR)
        std::size_t const per_call =
            hpx::parallel::detail::datapar_fill_applies<
                hpx::execution::parallel_policy, std::vector<double>::iterator,
                double>() ?
            hpx::parallel::traits::vector_pack_size_v<
                hpx::parallel::traits::vector_pack_type_t<double>> :
            1;
#else
        std::size_t const per_call = 1;
#endif
        check_split(
            [&](auto& policy) { hpx::fill(policy, c.begin(), c.end(), 4.0); },
            (std::max) (std::size_t(1), 4 / per_call), 1000 * per_call);
        HPX_TEST_EQ(c[0], 4.0);
    }

    auto const increment = [](double& d) { d += 1.0; };

    template <typename Body>
    auto for_each_with(Body body)
    {
        return [body](auto& policy, std::vector<double>& v) {
            hpx::for_each(policy, v.begin(), v.end(), body);
        };
    }

    // The caches a pool shares: those of at least half of the cores its
    // workers run on, and of more than one.
    constexpr bool shared_by_pool(
        std::size_t const cache_cores, std::size_t const pool_cores)
    {
        return hpx::execution::experimental::detail::is_cache_shared_by_pool(
            cache_cores, pool_cores);
    }

    // a last level per socket, of 20 cores: all pools of two sockets share it
    static_assert(shared_by_pool(20, 1));
    static_assert(shared_by_pool(20, 20));
    static_assert(shared_by_pool(20, 40));
    // a last level per 4 cores: only the small pools do
    static_assert(shared_by_pool(4, 4));
    static_assert(shared_by_pool(4, 8));
    static_assert(!shared_by_pool(4, 9));
    static_assert(!shared_by_pool(4, 128));
    // a core's own cache
    static_assert(!shared_by_pool(1, 1));
    static_assert(!shared_by_pool(1, 2));

    // The level whose rates loops of a footprint of up to max_footprint take.
    using hpx::execution::experimental::detail::get_cache_rate_level;

    constexpr bool takes_rates_of(
        std::array<hpx::threads::cache_info, 3> const& caches,
        std::size_t const pool_cores, int const level,
        std::size_t const max_footprint)
    {
        auto const result = get_cache_rate_level(caches, pool_cores);
        return result.level == level && result.max_footprint == max_footprint;
    }

    constexpr hpx::threads::cache_info cache(
        std::size_t const size, std::size_t const cores)
    {
        hpx::threads::cache_info info;
        info.size = size;
        info.cores = cores;
        return info;
    }

    constexpr std::size_t KiB = 1024;
    constexpr std::size_t MiB = 1024 * KiB;

    // an L3 per 4 cores: the pools that share it take its rates up to its
    // size, larger ones up to that of the L2
    constexpr std::array<hpx::threads::cache_info, 3> l3_per_4_cores = {
        {cache(32 * KiB, 1), cache(512 * KiB, 1), cache(16 * MiB, 4)}};
    static_assert(takes_rates_of(l3_per_4_cores, 4, 3, 16 * MiB));
    static_assert(takes_rates_of(l3_per_4_cores, 8, 3, 16 * MiB));
    static_assert(takes_rates_of(l3_per_4_cores, 9, 3, 512 * KiB));
    static_assert(takes_rates_of(l3_per_4_cores, 128, 3, 512 * KiB));
    // an L3 per socket of 20 cores
    constexpr std::array<hpx::threads::cache_info, 3> l3_per_socket = {
        {cache(32 * KiB, 1), cache(1 * MiB, 1), cache(27 * MiB, 20)}};
    static_assert(takes_rates_of(l3_per_socket, 1, 3, 27 * MiB));
    static_assert(takes_rates_of(l3_per_socket, 40, 3, 27 * MiB));
    // no L3, an L2 per 4 cores: larger pools take its rates up to the size of
    // the L1
    constexpr std::array<hpx::threads::cache_info, 3> l2_per_4_cores = {
        {cache(128 * KiB, 1), cache(12 * MiB, 4), cache(0, 0)}};
    static_assert(takes_rates_of(l2_per_4_cores, 4, 2, 12 * MiB));
    static_assert(takes_rates_of(l2_per_4_cores, 12, 2, 128 * KiB));
    // a last level per core, no caches known, and no cache of a core's own
    static_assert(takes_rates_of(
        {{cache(32 * KiB, 1), cache(1 * MiB, 1), cache(0, 0)}}, 1, 0, 0));
    static_assert(
        takes_rates_of({{cache(0, 0), cache(0, 0), cache(0, 0)}}, 4, 0, 0));
    static_assert(takes_rates_of(
        {{cache(0, 0), cache(0, 0), cache(16 * MiB, 4)}}, 128, 0, 0));

    // The largest footprint of the loops that take the rate of the last cache
    // above the first processing unit, 0 if none do.
    std::size_t last_cache_footprint()
    {
        auto const& topo = hpx::threads::get_topology();
        return get_cache_rate_level(
            {{topo.get_cache_info(0, 1), topo.get_cache_info(0, 2),
                topo.get_cache_info(0, 3)}},
            hpx::resource::get_partitioner().get_num_worker_cores())
            .max_footprint;
    }

    // The rates by the loop's footprint (step 3): the runtime builds them
    // from the last cache level and hpx.task_size_chunk_size's entries, set
    // below for memory and the private levels only; with a rate of 64 bytes
    // per ns for footprints of up to 1 MB, copying 4000 doubles (64 KB)
    // takes 0.125 ns per element and stays on one core, where it takes two
    // at the default rate.
    void test_memory_rates()
    {
        namespace exd = hpx::execution::experimental::detail;
        constexpr std::size_t any_footprint =
            (std::numeric_limits<std::size_t>::max)();

        // from the configuration: data in memory at 8 bytes per ns, data
        // that takes the rate of the last cache (where more than one core
        // shares it) at copy_bytes_per_ns (16); the private L1's 4096 bytes
        // per ns don't take part
        HPX_TEST_EQ(exd::get_copy_bytes_per_ns(any_footprint), std::size_t(8));
        std::size_t const shared = last_cache_footprint();
        if (shared != 0)
        {
            HPX_TEST_EQ(exd::get_copy_bytes_per_ns(1), std::size_t(16));
            HPX_TEST_EQ(exd::get_copy_bytes_per_ns(shared), std::size_t(16));
            HPX_TEST_EQ(exd::get_copy_bytes_per_ns(shared + 1), std::size_t(8));
        }
        else
        {
            HPX_TEST_EQ(exd::get_copy_bytes_per_ns(1), std::size_t(8));
        }

        // data in memory changed in place at 32 bytes per ns; the last
        // cache has no in-place rate, its data takes its copy rate
        HPX_TEST_EQ(
            exd::get_in_place_bytes_per_ns(any_footprint), std::size_t(32));
        if (shared != 0)
        {
            HPX_TEST_EQ(
                exd::get_in_place_bytes_per_ns(shared), std::size_t(16));
            HPX_TEST_EQ(
                exd::get_in_place_bytes_per_ns(shared + 1), std::size_t(32));
        }
        {
            // a copy of 4000 doubles (64 KB): at the last cache's 16 bytes
            // per ns (0.5 ns) two cores, in memory (8 bytes per ns, 1 ns)
            // four, never one as at 4096
            bool const in_cache = 2 * count * sizeof(double) <= shared;
            std::vector<double> a(count, 1.0), c(count, 0.0);
            check_split(
                [&](auto& policy) {
                    hpx::copy(policy, a.begin(), a.end(), c.begin());
                },
                in_cache ? 2 : 4, in_cache ? 2000 : 1000);
        }

        exd::set_memory_rates(
            {{std::size_t(1) << 20, 64}, {any_footprint, 16}});
        HPX_TEST_EQ(exd::get_copy_bytes_per_ns(1000), std::size_t(64));
        HPX_TEST_EQ(exd::get_copy_bytes_per_ns(2 << 20), std::size_t(16));

        std::vector<double> a(count, 1.0), c(count, 0.0);
        auto const copy = [&](auto& policy) {
            hpx::copy(policy, a.begin(), a.end(), c.begin());
        };
        check_split(copy, 1, count);

        // fill with memset: 8 bytes at 4 bytes per ns take 1 ns, 4 cores of
        // 1000 (at the default rate, 0.25 ns, one core)
        exd::set_memory_rates({{any_footprint, 4}});
        check_split(
            [&](auto& policy) { hpx::fill(policy, c.begin(), c.end(), 0.0); },
            4, 1000);
        HPX_TEST_EQ(c[0], 0.0);

        // A copy whose share per core fits a fast level although the whole
        // loop doesn't: 100000 doubles (1.6 MB) at 8 bytes per ns (1 ns per
        // element) need 100 cores of 1000 (1 us). The rate is that of the
        // whole footprint, not of a core's share (4096 bytes per ns, which
        // would give one core), so the loop runs on all available
        // cores up to 100.
        exd::set_memory_rates(
            {{std::size_t(1) << 20, 4096}, {any_footprint, 8}});
        {
            constexpr std::size_t large = 100000;
            std::vector<double> src(large, 1.0), dst(large, 0.0);
            recorded result;
            auto policy = recording_policy(result);
            hpx::copy(policy, src.begin(), src.end(), dst.begin());
            HPX_TEST(src == dst);

            std::size_t const available = (std::max) (std::size_t(1),
                hpx::execution::experimental::processing_units_count(
                    hpx::execution::parallel_executor()));
            HPX_TEST_EQ(result.cores, (std::min) (available, std::size_t(100)));
            HPX_TEST_EQ(result.chunk_size,
                available <= 1 ?
                    large :
                    (std::max) ((large + available - 1) / available,
                        std::size_t(1000)));
        }

        // without rates, copy_bytes_per_ns for every footprint
        exd::set_memory_rates({});
        HPX_TEST_EQ(exd::get_copy_bytes_per_ns(1000), std::size_t(16));
        check_split(copy, 2, 2000);
    }

    // Loops that write the elements they read touch fewer bytes than they
    // move (see hpx::task_size_and_time::footprint): their rate follows from
    // the bytes they touch, their time from the bytes they move. With a rate
    // of 64 bytes per ns for data that fits the limit and 4 above it, such a
    // loop over data whose moved bytes cross the limit but whose footprint
    // doesn't runs at 64 bytes per ns.
    void test_footprint_rates()
    {
        namespace exd = hpx::execution::experimental::detail;
        namespace utd = hpx::parallel::util::detail;
        constexpr std::size_t any_footprint =
            (std::numeric_limits<std::size_t>::max)();

        // an assignment touches what it moves, a swap half of it
        {
            auto const assign = utd::element_access_size<1, double*>();
            HPX_TEST_EQ(assign.bytes, sizeof(double));
            HPX_TEST_EQ(assign.footprint, std::size_t(0));

            auto const swap = utd::element_access_size<2, double*, float*>();
            HPX_TEST_EQ(swap.bytes, 2 * (sizeof(double) + sizeof(float)));
            HPX_TEST_EQ(swap.footprint, sizeof(double) + sizeof(float));

            auto const moved = utd::memory_task_size(16);
            HPX_TEST_EQ(moved.footprint, std::size_t(0));
            auto const in_place = utd::memory_task_size(16, 8);
            HPX_TEST_EQ(in_place.bytes, std::size_t(16));
            HPX_TEST_EQ(in_place.footprint, std::size_t(8));
            HPX_TEST(in_place.time == moved.time);
        }

        std::vector<double> a(count, 1.0), c(count, 0.0);

        // the footprint is carried through the wrappers
        {
            auto const wrapped = hpx::threads::detail::with_task_size(
                [](double) {}, utd::memory_task_size(16, 8));
            auto const timing =
                hpx::traits::get_task_timing<decltype(wrapped)>::call(wrapped);
            HPX_TEST_EQ(timing.bytes, std::size_t(16));
            HPX_TEST_EQ(timing.footprint, std::size_t(8));
        }

        // swap_ranges of 4000 doubles: 32 bytes moved per element (128 KB),
        // 16 touched (64 KB): 0.25 ns per element at 64 bytes per ns, one
        // core (at 4 bytes per ns 4 ns, all cores)
        exd::set_memory_rates({{std::size_t(64000), 64}, {any_footprint, 4}});
        check_split(
            [&](auto& policy) {
                hpx::swap_ranges(policy, a.begin(), a.end(), c.begin());
            },
            1, count);
        HPX_TEST_EQ(a[0], 0.0);
        HPX_TEST_EQ(c[count - 1], 1.0);

        exd::set_memory_rates({{std::size_t(32000), 64}, {any_footprint, 4}});

        // a bound function that moves 16 bytes and touches 8: 0.25 ns at 64
        // bytes per ns, one core (with its time alone, 1 ns, two)
        check_split(
            [&](auto& policy) {
                hpx::for_each(policy, c.begin(), c.end(),
                    hpx::bind(hpx::threads::detail::with_task_size(
                                  [](double& d, double value) { d *= value; },
                                  utd::memory_task_size(16, 8)),
                        hpx::placeholders::_1, 1.0));
            },
            1, count);
        HPX_TEST_EQ(c[0], 1.0);

        // a negation in place: 16 bytes moved per element (64 KB), 8 touched
        // (32 KB), 0.125 ns at 64 bytes per ns, one core
        check_split(
            [&](auto& policy) {
                hpx::transform(
                    policy, c.begin(), c.end(), c.begin(), std::negate<>());
            },
            1, count);
        HPX_TEST_EQ(c[0], -1.0);

        // into another sequence it touches what it moves: 2 ns at 4 bytes
        // per ns, eight cores of 500 iterations
        check_split(
            [&](auto& policy) {
                hpx::transform(
                    policy, c.begin(), c.end(), a.begin(), std::negate<>());
            },
            8, 500);
        HPX_TEST_EQ(a[0], 1.0);

        // a scan in place: the first step moves 16 bytes per element
        // (64 KB) and touches 8 (32 KB), 0.125 ns at 64 bytes per ns, but its
        // chain of floating-point adds takes 1 ns (iteration_factors::
        // scan_chain), 4 cores of 1000; into another sequence its bytes take
        // longer, eight cores, as the negation
        std::fill(c.begin(), c.end(), 1.0);
        check_split(
            [&](auto& policy) {
                hpx::inclusive_scan(
                    policy, c.begin(), c.end(), c.begin(), std::plus<>(), 0.0);
            },
            4, 1000);
        HPX_TEST_EQ(c[count - 1], static_cast<double>(count));
        check_split(
            [&](auto& policy) {
                hpx::exclusive_scan(
                    policy, c.begin(), c.end(), a.begin(), 0.0, std::plus<>());
            },
            8, 500);
        HPX_TEST_EQ(a[1], 1.0);

        // reverse swaps 2000 pairs: 32 bytes moved per pair (64 KB), 16
        // touched (32 KB), 0.25 ns at 64 bytes per ns, one core (at 4 bytes
        // per ns 4 ns per pair, all cores)
        {
            a[0] = 2.0;
            recorded result;
            auto policy = recording_policy(result);
            hpx::reverse(policy, a.begin(), a.end());
            HPX_TEST_EQ(result.cores, std::size_t(1));
            HPX_TEST_EQ(a[count - 1], 2.0);
        }

        exd::set_memory_rates({});
    }

    // Loops that write the elements they read take the rate at which a core
    // changes data in place (memory_rate::in_place_bytes_per_ns), the others
    // the copy rate of the same cache; without an in-place rate a level's
    // copy rate is used for both (test_memory_rates checks the ones from the
    // configuration).
    void test_in_place_rates()
    {
        namespace exd = hpx::execution::experimental::detail;
        constexpr std::size_t any_footprint =
            (std::numeric_limits<std::size_t>::max)();

        // without memory rates, copy_bytes_per_ns for both
        exd::set_memory_rates({});
        HPX_TEST_EQ(exd::get_in_place_bytes_per_ns(1000), std::size_t(16));

        // an in-place rate of 0 is the copy rate
        exd::set_memory_rates({{any_footprint, 4, 0}});
        HPX_TEST_EQ(exd::get_in_place_bytes_per_ns(1000), std::size_t(4));

        // copies at 4 bytes per ns, in place at 64
        exd::set_memory_rates({{any_footprint, 4, 64}});
        HPX_TEST_EQ(exd::get_copy_bytes_per_ns(1000), std::size_t(4));
        HPX_TEST_EQ(exd::get_in_place_bytes_per_ns(1000), std::size_t(64));

        std::vector<double> a(count, 1.0), c(count, 0.0);

        // a negation in place: 16 bytes moved per element, 0.125 ns at 64
        // bytes per ns, one core (at the copy rate 2 ns, eight cores)
        check_split(
            [&](auto& policy) {
                hpx::transform(
                    policy, c.begin(), c.end(), c.begin(), std::negate<>());
            },
            1, count);
        HPX_TEST_EQ(c[0], -0.0);

        // into another sequence it copies: 2 ns at 4 bytes per ns, eight
        // cores of 500 iterations
        check_split(
            [&](auto& policy) {
                hpx::transform(
                    policy, a.begin(), a.end(), c.begin(), std::negate<>());
            },
            8, 500);
        HPX_TEST_EQ(c[0], -1.0);

        // swap_ranges: 32 bytes moved per element, 0.25 ns at 64 bytes per
        // ns, one core
        auto const swap = [&](auto& policy) {
            hpx::swap_ranges(policy, a.begin(), a.end(), c.begin());
        };
        check_split(swap, 1, count);
        HPX_TEST_EQ(a[0], -1.0);

        // the other way around, copies at 64 bytes per ns, changes in place
        // at 4: a copy 0.125 ns per element, one core; swap_ranges 4 ns,
        // sixteen cores of 250 iterations
        exd::set_memory_rates({{any_footprint, 64, 4}});
        check_split(
            [&](auto& policy) {
                hpx::copy(policy, a.begin(), a.end(), c.begin());
            },
            1, count);
        check_split(swap, 16, 250);

        exd::set_memory_rates({});
    }

    // A core costs a scan more than it costs other loops
    // (iteration_factors::scan_chain): with a cost of a core of the
    // executor as large as that, 12000 iterations of 1 ns get the square root
    // of 17 cores in any other loop, and of half of that in a scan.
    void test_scan_core_cost()
    {
        namespace ex = hpx::execution::experimental;
        ex::detail::set_core_cost(
            hpx::experimental::iteration_factors::scan_chain.core_cost);

        constexpr std::size_t size = 12000;
        std::vector<double> a(size, 1.0), c(size, 0.0);
        std::size_t const available = (std::max) (std::size_t(1),
            ex::processing_units_count(hpx::execution::parallel_executor()));

        recorded other;
        auto policy = recording_policy(other);
        hpx::transform(policy, a.begin(), a.end(), c.begin(),
            hpx::timed_task([](double d) { return d; }, picoseconds(1000)));
        HPX_TEST_EQ(other.cores, (std::min) (std::size_t(4), available));

        recorded scan;
        auto scan_policy = recording_policy(scan);
        hpx::inclusive_scan(
            scan_policy, a.begin(), a.end(), c.begin(), std::plus<>(), 0.0);
        HPX_TEST_EQ(scan.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], static_cast<double>(size));

        scan = recorded();
        hpx::exclusive_scan(
            scan_policy, a.begin(), a.end(), c.begin(), 0.0, std::plus<>());
        HPX_TEST_EQ(scan.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], static_cast<double>(size - 1));

        // a scan by key as well
        std::vector<int> const keys(size, 1);
        scan = recorded();
        hpx::experimental::inclusive_scan_by_key(
            scan_policy, keys.begin(), keys.end(), a.begin(), c.begin());
        HPX_TEST_EQ(scan.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], static_cast<double>(size));

        scan = recorded();
        hpx::experimental::exclusive_scan_by_key(
            scan_policy, keys.begin(), keys.end(), a.begin(), c.begin(), 0.0);
        HPX_TEST_EQ(scan.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], static_cast<double>(size - 1));

        // a loop body with that cost, through the wrappers of for_each and
        // for_loop
        hpx::threads::task_size_and_time timing{
            hpx::threads::task_size::nano, picoseconds(1000)};
        timing.core_cost =
            hpx::experimental::iteration_factors::scan_chain.core_cost;

        recorded body;
        auto body_policy = recording_policy(body);
        hpx::for_each(body_policy, c.begin(), c.end(),
            hpx::threads::detail::with_task_size(
                [](double& d) { d = 1.0; }, timing));
        HPX_TEST_EQ(body.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], 1.0);

        // and through a bound function
        body = recorded();
        hpx::for_each(body_policy, c.begin(), c.end(),
            hpx::bind(hpx::threads::detail::with_task_size(
                          [](double& d, double value) { d = value; }, timing),
                hpx::placeholders::_1, 1.5));
        HPX_TEST_EQ(body.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], 1.5);

        body = recorded();
        hpx::experimental::for_loop(body_policy, std::size_t(0), size,
            hpx::threads::detail::with_task_size(
                [&c](std::size_t i) { c[i] = 2.0; }, timing));
        HPX_TEST_EQ(body.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], 2.0);

        // through task_size_of_iteration, with a time and with a size only
        body = recorded();
        hpx::transform(body_policy, a.begin(), a.end(), c.begin(),
            hpx::threads::detail::with_task_size(
                [](double) { return 3.0; }, timing));
        HPX_TEST_EQ(body.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], 3.0);

        timing.time = picoseconds(0);
        body = recorded();
        hpx::transform(body_policy, a.begin(), a.end(), c.begin(),
            hpx::threads::detail::with_task_size(
                [](double) { return 4.0; }, timing));
        HPX_TEST_EQ(body.cores, (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(c[size - 1], 4.0);

        // the cost of the operation adds to the one of the scan: a core
        // costs six times what it costs other loops, which leaves the square
        // root of a sixth of 17
        timing.time = picoseconds(1000);
        timing.core_cost *= 4;
        scan = recorded();
        hpx::inclusive_scan(scan_policy, a.begin(), a.end(), c.begin(),
            hpx::threads::detail::with_task_size(std::plus<double>(), timing),
            0.0);
        HPX_TEST_EQ(scan.cores, std::size_t(1));
        HPX_TEST_EQ(c[size - 1], static_cast<double>(size));

        ex::detail::set_core_cost(std::chrono::nanoseconds(0));
    }

    void check_strided_result(recorded const& result,
        std::size_t const num_calls, std::size_t const distance,
        std::size_t const stride, std::size_t const cores,
        std::size_t const min_calls)
    {
        std::size_t const available = (std::max) (std::size_t(1),
            hpx::execution::experimental::processing_units_count(
                hpx::execution::parallel_executor()));
        std::size_t const expected_cores = (std::min) (cores, available);
        std::size_t const expected_chunk_calls = expected_cores <= 1 ?
            num_calls :
            (std::max) ((num_calls + expected_cores - 1) / expected_cores,
                min_calls);
        std::size_t const expected_chunk = expected_cores <= 1 ?
            distance :
            (std::min) (distance, expected_chunk_calls * stride);

        HPX_TEST_EQ(result.cores, expected_cores);
        HPX_TEST_EQ(result.chunk_size, expected_chunk);
    }

    template <typename Run>
    void check_strided_loop(Run&& run, std::size_t const num_calls,
        std::size_t const distance, std::size_t const stride,
        std::size_t const cores, std::size_t const min_calls)
    {
        std::vector<double> v(distance, 0.0);
        recorded result;
        auto policy = recording_policy(result);
        run(policy, v);

        check_strided_result(
            result, num_calls, distance, stride, cores, min_calls);

        std::size_t visited = 0;
        std::size_t wrong = 0;
        for (std::size_t i = 0; i != distance; ++i)
        {
            double const expected = (i % stride == 0) ? 1.0 : 0.0;
            wrong += v[i] != expected ? 1 : 0;
            visited += v[i] == 1.0 ? 1 : 0;
        }
        HPX_TEST_EQ(wrong, std::size_t(0));
        HPX_TEST_EQ(visited, num_calls);
    }

    void test_strided_loops()
    {
        constexpr std::size_t stride = 100;
        constexpr std::size_t distance = (count - 1) * stride + 1;

        {
            constexpr std::size_t calls = 1000;
            constexpr std::size_t dist = (calls - 1) * stride + 1;
            std::vector<double> v(dist, 0.0);
            recorded result;
            auto policy =
                hpx::execution::par.on(hpx::execution::parallel_executor())
                    .with(recording_parameters(&result, 2500ns, 8));
            hpx::experimental::for_loop_n_strided(policy, std::size_t(0), calls,
                stride,
                hpx::timed_task([&v](std::size_t i) { v[i] += 1.0; },
                    std::chrono::nanoseconds(1)));

            HPX_TEST_EQ(result.cores, std::size_t(1));
            HPX_TEST_EQ(result.max_chunks, std::size_t(1));
            HPX_TEST_EQ(result.chunk_size, dist);

            for (std::size_t i = 0; i != dist; ++i)
            {
                HPX_TEST_EQ(v[i], (i % stride == 0) ? 1.0 : 0.0);
            }
        }

        check_strided_loop(
            [stride](auto& policy, std::vector<double>& v) {
                hpx::experimental::for_loop_n_strided(policy, std::size_t(0),
                    count, stride,
                    hpx::timed_task([&v](std::size_t i) { v[i] += 1.0; },
                        picoseconds(250)));
            },
            count, distance, stride, 1, count);

        check_strided_loop(
            [stride](auto& policy, std::vector<double>& v) {
                hpx::experimental::for_loop_n_strided(policy, std::size_t(0),
                    count, stride,
                    hpx::timed_task([&v](std::size_t i) { v[i] += 1.0; },
                        picoseconds(500)));
            },
            count, distance, stride, 2, 2000);

        check_strided_loop(
            [stride](auto& policy, std::vector<double>& v) {
                hpx::experimental::for_loop_n_strided(policy, std::size_t(0),
                    count, stride,
                    hpx::timed_task([&v](std::size_t i) { v[i] += 1.0; },
                        picoseconds(750)));
            },
            count, distance, stride, 3, 1334);

        check_strided_loop(
            [stride](auto& policy, std::vector<double>& v) {
                hpx::experimental::for_loop_n_strided(policy, std::size_t(0),
                    count, stride,
                    hpx::nano_task([&v](std::size_t i) { v[i] += 1.0; }));
            },
            count, distance, stride, 4, 1000);

        constexpr std::size_t range_distance = count * stride;
        check_strided_loop(
            [stride](auto& policy, std::vector<double>& v) {
                hpx::experimental::for_loop_strided(policy, std::size_t(0),
                    v.size(), stride,
                    hpx::timed_task([&v](std::size_t i) { v[i] += 1.0; },
                        picoseconds(500)));
            },
            count, range_distance, stride, 2, 2000);

        check_strided_loop(
            [](auto& policy, std::vector<double>& v) {
                hpx::experimental::for_loop_n_strided(policy, std::size_t(0),
                    count, std::size_t(1),
                    hpx::timed_task([&v](std::size_t i) { v[i] += 1.0; },
                        picoseconds(500)));
            },
            count, count, 1, 2, 2000);
    }

    int hpx_main(int, char**)
    {
        // a nano body: 4000 iterations of 1 ns, 4 cores of 1000
        check_cores(for_each_with(hpx::nano_task(increment)), 4, 1000);

        // 0.25 ns: a core takes 4000 iterations, one core
        check_cores(for_each_with(hpx::timed_task(increment, picoseconds(250))),
            1, count);

        // 0.5 ns: a core takes 2000 iterations, two cores
        check_cores(for_each_with(hpx::timed_task(increment, picoseconds(500))),
            2, 2000);

        // 0.75 ns: a core takes 1333 iterations, three cores, chunks of
        // at least 1 us (1334 iterations)
        check_cores(for_each_with(hpx::timed_task(increment, picoseconds(750))),
            3, 1334);

        // through a wrapper that forwards the time
        check_cores(for_each_with(hpx::bind_front(
                        hpx::timed_task(increment, picoseconds(250)))),
            1, count);

        // through task_size_of_iteration: transform
        check_cores(
            [](auto& policy, std::vector<double>& v) {
                hpx::transform(policy, v.begin(), v.end(), v.begin(),
                    hpx::timed_task(
                        [](double d) { return d + 1.0; }, picoseconds(250)));
            },
            1, count);

        // through for_loop's wrapper
        check_cores(
            [](auto& policy, std::vector<double>& v) {
                hpx::experimental::for_loop(policy, std::size_t(0), v.size(),
                    hpx::timed_task([&v](std::size_t i) { v[i] += 1.0; },
                        picoseconds(250)));
            },
            1, count);

        // test_memory_rates checks the rate from the configuration first and
        // clears the rates at its end (as does test_footprint_rates), so that
        // test_byte_rates sees
        // copy_bytes_per_ns for every footprint, whatever the caches
        test_memory_rates();
        test_footprint_rates();
        test_in_place_rates();
        test_byte_rates();
        test_scan_core_cost();
        test_strided_loops();

        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    // rates for data in memory, copied and changed in place, and in the
    // private L1 (see test_memory_rates); no rate for the L2, which is the
    // shared last level where there is no L3 (Apple's M processors); an
    // entry of the parallel executor (the minimal chunk time the checks
    // give anyway) replaces its default costs, whose start cost would run
    // these short loops on one core, with the global defaults (no costs)
    hpx::local::init_params params;
    params.cfg = {"hpx.task_size_chunk_size.copy_bytes_per_ns_memory=8",
        "hpx.task_size_chunk_size.in_place_bytes_per_ns_memory=32",
        "hpx.task_size_chunk_size.copy_bytes_per_ns_l1=4096",
        "hpx.task_size_chunk_size.parallel.min_chunk_time_us!=1"};
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, params), 0);
    return hpx::util::report_errors();
}
