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
// (0.75 ns), fill 8 bytes (0.25 ns).

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/timing.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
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
        auto policy = hpx::execution::par.with(recording_parameters(&result));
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
        auto policy = hpx::execution::par.with(recording_parameters(&result));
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

        // fill writes 8 bytes, 0.25 ns
        check_split(
            [&](auto& policy) { hpx::fill(policy, c.begin(), c.end(), 4.0); },
            1, 4000);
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
        auto policy = hpx::execution::par.with(recording_parameters(&result));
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
            auto policy = hpx::execution::par.with(
                recording_parameters(&result, 2500ns, 8));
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

        test_byte_rates();
        test_strided_loops();

        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
