//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <limits>
#include <type_traits>
#include <vector>

namespace {

    namespace detail = hpx::parallel::util::detail;

    constexpr std::size_t size_max = (std::numeric_limits<std::size_t>::max)();
    static_assert(detail::iteration_count(0, 100) == 0);
    static_assert(detail::iteration_count(99901, 1) == 99901);
    static_assert(detail::iteration_count(99901, 100) == 1000);
    static_assert(detail::iteration_count(100000, 100) == 1000);
    static_assert(detail::iteration_count(5, 100) == 1);
    static_assert(detail::iteration_count(size_max, size_max) == 1);
    static_assert(detail::iteration_count(size_max, size_max / 2 + 1) == 2);

    static_assert(detail::strided_chunk_distance(0, 99901, 100) == 0);
    static_assert(detail::strided_chunk_distance(10, 0, 100) == 0);
    static_assert(detail::strided_chunk_distance(250, 99901, 1) == 250);
    static_assert(detail::strided_chunk_distance(120000, 99901, 1) == 99901);
    static_assert(detail::strided_chunk_distance(10, 99901, 100) == 1000);
    static_assert(detail::strided_chunk_distance(999, 99901, 100) == 99900);
    static_assert(detail::strided_chunk_distance(1000, 99901, 100) == 99901);
    static_assert(detail::strided_chunk_distance(1, 5, 100) == 5);
    static_assert(
        detail::strided_chunk_distance(2, size_max, size_max / 2 + 1) ==
        size_max);

    struct hook_record
    {
        std::size_t measure_num_tasks = 0;
        std::size_t test_returned_calls = 0;
        std::size_t pu_num_tasks = 0;
        std::size_t max_chunks_num_tasks = 0;
        std::size_t chunk_size_num_tasks = 0;
        std::size_t collected_count = 0;
        std::size_t collected_max_chunks = 0;
        std::size_t collected_chunk_size = 0;
        bool collect_called = false;
        std::vector<std::size_t> remaining_calls_seen;
    };

    template <bool Testing, bool Variable>
    struct parameter_mode_tags
    {
    };

    template <>
    struct parameter_mode_tags<true, false>
    {
        using invokes_testing_function = std::true_type;
    };

    template <>
    struct parameter_mode_tags<false, true>
    {
        using has_variable_chunk_size = std::true_type;
    };

    template <bool Testing, bool Variable>
    struct recording_parameters : parameter_mode_tags<Testing, Variable>
    {
        recording_parameters(hook_record* out, std::size_t const cores,
            std::size_t const chunk_calls,
            std::size_t const test_calls = 0) noexcept
          : out_(out)
          , cores_(cores)
          , chunk_calls_(chunk_calls)
          , test_calls_(test_calls)
        {
        }

        template <typename Executor, typename F>
        std::chrono::nanoseconds measure_iteration(
            Executor&&, F&& f, std::size_t const num_tasks) const
            requires(Testing)
        {
            out_->measure_num_tasks = num_tasks;
            out_->test_returned_calls = f(test_calls_);
            return std::chrono::nanoseconds(10);
        }

        template <typename Executor>
        std::size_t processing_units_count(Executor&&,
            hpx::chrono::steady_duration const&,
            std::size_t const num_tasks) const noexcept
        {
            out_->pu_num_tasks = num_tasks;
            return cores_;
        }

        template <typename Executor>
        std::size_t maximal_number_of_chunks(Executor&&, std::size_t const,
            std::size_t const num_tasks) const noexcept
        {
            out_->max_chunks_num_tasks = num_tasks;
            return 0;
        }

        template <typename Executor>
        std::size_t get_chunk_size(Executor&&,
            hpx::chrono::steady_duration const&, std::size_t const cores,
            std::size_t const num_tasks) const
        {
            out_->chunk_size_num_tasks = num_tasks;
            if constexpr (Variable)
            {
                out_->remaining_calls_seen.push_back(num_tasks);
                return (std::max) (chunk_calls_,
                    (num_tasks + cores - 1) / cores);
            }
            return chunk_calls_;
        }

        template <typename Executor>
        void collect_execution_parameters(Executor&&, std::size_t const count,
            std::size_t const, std::size_t const max_chunks,
            std::size_t const chunk_size) const noexcept
        {
            out_->collect_called = true;
            out_->collected_count = count;
            out_->collected_max_chunks = max_chunks;
            out_->collected_chunk_size = chunk_size;
        }

        hook_record* out_;
        std::size_t cores_;
        std::size_t chunk_calls_;
        std::size_t test_calls_;
    };

    struct task_size_record
    {
        std::size_t sync_calls = 0;
        std::size_t bulk_calls = 0;
        std::vector<hpx::threads::task_size> sizes;
        std::vector<std::size_t> iterations;
        std::vector<std::size_t> chunk_distances;
    };

    struct task_size_recording_executor
    {
        using execution_category = hpx::execution::parallel_execution_tag;

        explicit task_size_recording_executor(task_size_record* out) noexcept
          : out_(out)
        {
        }

        template <typename F, typename Elem>
        void sync_execute(F&& f, Elem const& elem) const
        {
            ++out_->sync_calls;
            out_->sizes.push_back(
                hpx::traits::get_task_size<std::decay_t<F>>::call(f));
            out_->iterations.push_back(f.iterations_);
            out_->chunk_distances.push_back(hpx::get<1>(elem));
            HPX_INVOKE(HPX_FORWARD(F, f), elem);
        }

        template <typename F, typename Shape, typename... Ts>
        std::vector<hpx::future<void>> bulk_async_execute(
            F f, Shape const& shape, Ts&&... ts) const
        {
            ++out_->bulk_calls;
            out_->sizes.push_back(
                hpx::traits::get_task_size<std::decay_t<F>>::call(f));
            out_->iterations.push_back(f.iterations_);

            std::vector<hpx::future<void>> results;
            for (auto const& elem : shape)
            {
                results.push_back(
                    hpx::async(hpx::launch::async, f, elem, ts...));
            }
            return results;
        }

        task_size_record* out_;
    };
}    // namespace

namespace hpx::execution::experimental {

    template <bool Testing, bool Variable>
    struct is_executor_parameters<recording_parameters<Testing, Variable>>
      : std::true_type
    {
    };

    template <>
    struct is_one_way_executor<task_size_recording_executor> : std::true_type
    {
    };

    template <>
    struct is_two_way_executor<task_size_recording_executor> : std::true_type
    {
    };

    template <>
    struct is_bulk_two_way_executor<task_size_recording_executor>
      : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

namespace {

    template <typename T>
    void check_strided_visits(
        std::vector<T> const& v, std::size_t const stride)
    {
        for (std::size_t i = 0; i != v.size(); ++i)
        {
            HPX_TEST_EQ(v[i], static_cast<T>(i % stride == 0 ? 1 : 0));
        }
    }

    void test_fixed_sizing()
    {
        constexpr std::size_t calls = 1000;
        constexpr std::size_t stride = 100;
        constexpr std::size_t distance = (calls - 1) * stride + 1;

        {
            hook_record rec;
            std::vector<double> v(distance, 0.0);
            auto policy = hpx::execution::par_unseq.with(
                recording_parameters<false, false>(&rec, 4, 250));

            hpx::experimental::for_loop_strided(policy, v.begin(), v.end(),
                stride, hpx::nano_task([](auto it) { *it += 1.0; }));

            HPX_TEST_EQ(rec.pu_num_tasks, calls);
            HPX_TEST_EQ(rec.max_chunks_num_tasks, calls);
            HPX_TEST_EQ(rec.chunk_size_num_tasks, calls);
            HPX_TEST_EQ(rec.collected_count, distance);
            HPX_TEST_EQ(rec.collected_max_chunks, std::size_t(4));
            HPX_TEST_EQ(rec.collected_chunk_size, std::size_t(250) * stride);
            check_strided_visits(v, stride);
        }

        {
            constexpr std::size_t small_dist = 50;
            std::size_t live_out = 0;
            std::vector<std::size_t> v(small_dist, 0);

            hpx::experimental::for_loop_strided(
                hpx::execution::par.with(
                    hpx::execution::experimental::static_chunk_size(12)),
                std::size_t(0), small_dist, stride,
                hpx::experimental::induction(live_out),
                [&v](std::size_t i, std::size_t ind) {
                    HPX_TEST_EQ(ind, std::size_t(0));
                    ++v[i];
                });

            HPX_TEST_EQ(live_out, std::size_t(1));
            check_strided_visits(v, stride);
        }
    }

    void test_testing_function_sizing()
    {
        constexpr std::size_t calls = 1000;
        constexpr std::size_t stride = 100;
        constexpr std::size_t distance = (calls - 1) * stride + 1;

        {
            hook_record rec;
            std::vector<std::size_t> v(distance, 0);
            std::size_t live_out = 0;
            auto policy = hpx::execution::par.with(
                recording_parameters<true, false>(&rec, 2, 495, 10));

            hpx::experimental::for_loop_n_strided(
                policy, std::size_t(0), calls, stride,
                hpx::experimental::induction(live_out),
                [&v, stride](std::size_t i, std::size_t ind) {
                    HPX_TEST_EQ(i / stride, ind);
                    ++v[i];
                });

            HPX_TEST_EQ(rec.measure_num_tasks, calls);
            HPX_TEST_EQ(rec.test_returned_calls, std::size_t(10));
            HPX_TEST_EQ(rec.pu_num_tasks, std::size_t(990));
            HPX_TEST_EQ(rec.max_chunks_num_tasks, std::size_t(990));
            HPX_TEST_EQ(rec.chunk_size_num_tasks, std::size_t(990));
            HPX_TEST(rec.collect_called);
            HPX_TEST_EQ(rec.collected_count, distance - 10 * stride);
            HPX_TEST_EQ(rec.collected_max_chunks, std::size_t(2));
            HPX_TEST_EQ(rec.collected_chunk_size, std::size_t(495) * stride);
            HPX_TEST_EQ(live_out, calls);
            check_strided_visits(v, stride);
        }

        {
            hook_record rec;
            std::vector<std::size_t> v(50, 0);
            auto policy = hpx::execution::par.with(
                recording_parameters<true, false>(&rec, 2, 10, 5));

            hpx::experimental::for_loop_strided(policy, std::size_t(0),
                std::size_t(50), stride, [&v](std::size_t i) { ++v[i]; });

            HPX_TEST_EQ(rec.measure_num_tasks, std::size_t(1));
            HPX_TEST_EQ(rec.test_returned_calls, std::size_t(1));
            HPX_TEST(!rec.collect_called);
            check_strided_visits(v, stride);
        }
    }

    void test_variable_chunk_sizing()
    {
        constexpr std::size_t calls = 10;
        constexpr std::size_t stride = 100;
        constexpr std::size_t distance = (calls - 1) * stride + 1;

        hook_record rec;
        std::vector<std::size_t> v(distance, 0);
        std::size_t live_out = 0;
        auto policy = hpx::execution::par.with(
            recording_parameters<false, true>(&rec, 2, 3));

        hpx::experimental::for_loop_n_strided(
            policy, std::size_t(0), calls, stride,
            hpx::experimental::induction(live_out),
            [&v, stride](std::size_t i, std::size_t ind) {
                HPX_TEST_EQ(i / stride, ind);
                ++v[i];
            });

        HPX_TEST_EQ(rec.pu_num_tasks, calls);
        HPX_TEST_EQ(rec.max_chunks_num_tasks, calls);
        HPX_TEST_EQ(rec.remaining_calls_seen.size(), std::size_t(3));
        HPX_TEST_EQ(rec.remaining_calls_seen[0], std::size_t(10));
        HPX_TEST_EQ(rec.remaining_calls_seen[1], std::size_t(5));
        HPX_TEST_EQ(rec.remaining_calls_seen[2], std::size_t(2));
        HPX_TEST_EQ(live_out, calls);
        check_strided_visits(v, stride);
    }

    void test_one_core_and_task_size()
    {
        using hpx::threads::task_size;
        constexpr std::size_t stride = 100;
        auto const params = hpx::execution::experimental::task_size_chunk_size(
            std::chrono::nanoseconds(2500), 8);

        {
            constexpr std::size_t calls = 1000;
            constexpr std::size_t distance = (calls - 1) * stride + 1;
            task_size_record rec;
            task_size_recording_executor exec(&rec);
            std::vector<std::size_t> v(distance, 0);

            hpx::experimental::for_loop_n_strided(
                hpx::execution::par.on(exec).with(params), std::size_t(0),
                calls, stride,
                hpx::timed_task([&v](std::size_t i) { ++v[i]; },
                    std::chrono::nanoseconds(1)));

            HPX_TEST_EQ(rec.sync_calls, std::size_t(1));
            HPX_TEST_EQ(rec.bulk_calls, std::size_t(0));
            HPX_TEST_EQ(rec.sizes.size(), std::size_t(1));
            HPX_TEST(rec.sizes[0] == task_size::small_);
            HPX_TEST_EQ(rec.iterations[0], calls);
            HPX_TEST_EQ(rec.chunk_distances[0], distance);
            check_strided_visits(v, stride);
        }

        {
            constexpr std::size_t small_dist = 50;
            task_size_record rec;
            task_size_recording_executor exec(&rec);
            std::vector<std::size_t> v(small_dist, 0);

            hpx::experimental::for_loop_strided(
                hpx::execution::par.on(exec).with(params), std::size_t(0),
                small_dist, stride,
                hpx::timed_task([&v](std::size_t i) { ++v[i]; },
                    hpx::chrono::picoseconds(500)));

            HPX_TEST_EQ(rec.sync_calls, std::size_t(1));
            HPX_TEST_EQ(rec.bulk_calls, std::size_t(0));
            HPX_TEST_EQ(rec.sizes.size(), std::size_t(1));
            HPX_TEST(rec.sizes[0] == task_size::nano);
            HPX_TEST_EQ(rec.iterations[0], std::size_t(1));
            HPX_TEST_EQ(rec.chunk_distances[0], small_dist);
            check_strided_visits(v, stride);
        }

        {
            task_size_record rec;
            task_size_recording_executor exec(&rec);
            std::atomic<std::size_t> visited(0);

            hpx::experimental::for_loop_n_strided(
                hpx::execution::par(hpx::execution::task)
                    .on(exec)
                    .with(hpx::execution::experimental::task_size_chunk_size()),
                std::size_t(0), std::size_t(50), stride,
                hpx::timed_task(
                    [&visited](std::size_t) {
                        visited.fetch_add(1, std::memory_order_relaxed);
                    },
                    hpx::chrono::picoseconds(500)))
                .get();

            HPX_TEST_EQ(visited.load(), std::size_t(50));
            HPX_TEST_EQ(rec.sync_calls, std::size_t(0));
            HPX_TEST_EQ(rec.bulk_calls, std::size_t(1));
            HPX_TEST_EQ(rec.sizes.size(), std::size_t(1));
            HPX_TEST(rec.sizes[0] == task_size::nano);
            HPX_TEST_EQ(rec.iterations[0], std::size_t(50));
        }
    }
}    // namespace

int hpx_main()
{
    test_fixed_sizing();
    test_testing_function_sizing();
    test_variable_chunk_sizing();
    test_one_core_and_task_size();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
