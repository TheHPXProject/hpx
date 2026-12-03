//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/parallel/util/detail/chunk_size.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

    namespace detail = hpx::parallel::util::detail;

    constexpr std::size_t size_max = (std::numeric_limits<std::size_t>::max)();
    static_assert(detail::strided_iteration_count(0, 100) == 0);
    static_assert(detail::strided_iteration_count(99901, 1) == 99901);
    static_assert(detail::strided_iteration_count(99901, 100) == 1000);
    static_assert(detail::strided_iteration_count(100000, 100) == 1000);
    static_assert(detail::strided_iteration_count(5, 100) == 1);
    static_assert(detail::strided_iteration_count(size_max, size_max) == 1);
    static_assert(
        detail::strided_iteration_count(size_max, size_max / 2 + 1) == 2);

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

    struct fixed_hook_record
    {
        std::size_t pu_num_tasks = 0;
        std::size_t max_chunks_num_tasks = 0;
        std::size_t chunk_size_num_tasks = 0;
        std::size_t collected_count = 0;
        std::size_t collected_cores = 0;
        std::size_t collected_max_chunks = 0;
        std::size_t collected_chunk_size = 0;
    };

    struct fixed_recording_parameters
    {
        explicit fixed_recording_parameters(
            fixed_hook_record* out, std::size_t const chunk_calls) noexcept
          : out_(out)
          , chunk_calls_(chunk_calls)
        {
        }

        template <typename Executor>
        std::size_t processing_units_count(Executor&&,
            hpx::chrono::steady_duration const&,
            std::size_t const num_tasks) const noexcept
        {
            out_->pu_num_tasks = num_tasks;
            return 4;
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
            hpx::chrono::steady_duration const&, std::size_t const,
            std::size_t const num_tasks) const noexcept
        {
            out_->chunk_size_num_tasks = num_tasks;
            return chunk_calls_;
        }

        template <typename Executor>
        void collect_execution_parameters(Executor&&, std::size_t const count,
            std::size_t const cores, std::size_t const max_chunks,
            std::size_t const chunk_size) const noexcept
        {
            out_->collected_count = count;
            out_->collected_cores = cores;
            out_->collected_max_chunks = max_chunks;
            out_->collected_chunk_size = chunk_size;
        }

        fixed_hook_record* out_;
        std::size_t chunk_calls_;
    };

    struct testing_hook_record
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
    };

    struct testing_recording_parameters
    {
        using invokes_testing_function = std::true_type;

        testing_recording_parameters(testing_hook_record* out,
            std::size_t const test_calls,
            std::size_t const chunk_calls) noexcept
          : out_(out)
          , test_calls_(test_calls)
          , chunk_calls_(chunk_calls)
        {
        }

        template <typename Executor, typename F>
        std::chrono::nanoseconds measure_iteration(
            Executor&&, F&& f, std::size_t const num_tasks) const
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
            return 2;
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
            hpx::chrono::steady_duration const&, std::size_t const,
            std::size_t const num_tasks) const noexcept
        {
            out_->chunk_size_num_tasks = num_tasks;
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

        testing_hook_record* out_;
        std::size_t test_calls_;
        std::size_t chunk_calls_;
    };

    struct variable_hook_record
    {
        std::size_t pu_num_tasks = 0;
        std::size_t max_chunks_num_tasks = 0;
        std::vector<std::size_t> remaining_calls_seen;
    };

    struct variable_recording_parameters
    {
        using has_variable_chunk_size = std::true_type;

        explicit variable_recording_parameters(
            variable_hook_record* out, std::size_t const min_calls) noexcept
          : out_(out)
          , min_calls_(min_calls)
        {
        }

        template <typename Executor>
        std::size_t processing_units_count(Executor&&,
            hpx::chrono::steady_duration const&,
            std::size_t const num_tasks) const noexcept
        {
            out_->pu_num_tasks = num_tasks;
            return 2;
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
            out_->remaining_calls_seen.push_back(num_tasks);
            return (std::max) (min_calls_, (num_tasks + cores - 1) / cores);
        }

        variable_hook_record* out_;
        std::size_t min_calls_;
    };

    struct task_size_recording_executor
    {
        using execution_category = hpx::execution::parallel_execution_tag;

        explicit task_size_recording_executor(
            std::vector<hpx::threads::task_size>* sizes,
            std::vector<std::size_t>* iterations) noexcept
          : sizes_(sizes)
          , iterations_(iterations)
        {
        }

        template <typename F, typename Shape, typename... Ts>
        std::vector<hpx::future<void>> bulk_async_execute(
            F f, Shape const& shape, Ts&&... ts) const
        {
            sizes_->push_back(
                hpx::traits::get_task_size<std::decay_t<F>>::call(f));
            iterations_->push_back(f.iterations_);

            std::vector<hpx::future<void>> results;
            for (auto const& elem : shape)
            {
                results.push_back(
                    hpx::async(hpx::launch::async, f, elem, ts...));
            }
            return results;
        }

        std::vector<hpx::threads::task_size>* sizes_;
        std::vector<std::size_t>* iterations_;
    };
}    // namespace

namespace hpx::execution::experimental {

    template <>
    struct is_executor_parameters<fixed_recording_parameters> : std::true_type
    {
    };

    template <>
    struct is_executor_parameters<testing_recording_parameters> : std::true_type
    {
    };

    template <>
    struct is_executor_parameters<variable_recording_parameters>
      : std::true_type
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

    void test_fixed_sizing()
    {
        constexpr std::size_t calls = 1000;
        constexpr std::size_t stride = 100;
        constexpr std::size_t distance = (calls - 1) * stride + 1;

        {
            fixed_hook_record rec;
            std::vector<std::size_t> v(distance, 0);
            auto policy = hpx::execution::par.with(
                fixed_recording_parameters(&rec, 250));

            hpx::experimental::for_loop_n_strided(
                policy, std::size_t(0), calls, stride,
                [&v](std::size_t i) { ++v[i]; });

            HPX_TEST_EQ(rec.pu_num_tasks, calls);
            HPX_TEST_EQ(rec.max_chunks_num_tasks, calls);
            HPX_TEST_EQ(rec.chunk_size_num_tasks, calls);
            HPX_TEST_EQ(rec.collected_count, distance);
            HPX_TEST_EQ(rec.collected_max_chunks, std::size_t(4));
            HPX_TEST_EQ(rec.collected_chunk_size, std::size_t(250) * stride);

            for (std::size_t i = 0; i != distance; ++i)
            {
                HPX_TEST_EQ(v[i], (i % stride == 0) ? std::size_t(1) : 0);
            }
        }

        {
            fixed_hook_record rec;
            std::vector<double> v(distance, 0.0);
            auto policy = hpx::execution::par_unseq.with(
                fixed_recording_parameters(&rec, 250));

            hpx::experimental::for_loop_strided(policy, v.begin(), v.end(),
                stride, hpx::nano_task([](auto it) { *it += 1.0; }));

            HPX_TEST_EQ(rec.pu_num_tasks, calls);
            HPX_TEST_EQ(rec.max_chunks_num_tasks, calls);
            HPX_TEST_EQ(rec.chunk_size_num_tasks, calls);
            HPX_TEST_EQ(rec.collected_chunk_size, std::size_t(250) * stride);

            for (std::size_t i = 0; i != distance; ++i)
            {
                HPX_TEST_EQ(v[i], (i % stride == 0) ? 1.0 : 0.0);
            }
        }

        {
            fixed_hook_record rec;
            auto policy = hpx::execution::par.with(
                fixed_recording_parameters(&rec, 1000));
            std::size_t it = 0;
            std::size_t count = distance;
            std::size_t cores = 0;

            auto shape = detail::get_bulk_iteration_shape(
                policy, [](std::size_t) {}, it, count, cores, stride);

            HPX_TEST_EQ(rec.pu_num_tasks, calls);
            HPX_TEST_EQ(rec.collected_max_chunks, std::size_t(1));
            HPX_TEST_EQ(rec.collected_chunk_size, distance);
            HPX_TEST_EQ(hpx::util::size(shape), std::size_t(1));
            HPX_TEST_EQ(hpx::get<1>(*shape.begin()), distance);
        }

        {
            constexpr std::size_t small_dist = 50;
            std::size_t live_out = 0;
            std::vector<std::size_t> v(small_dist, 0);
            hpx::experimental::for_loop_strided(
                hpx::execution::par.with(
                    hpx::execution::experimental::static_chunk_size(12)),
                std::size_t(0), small_dist, std::size_t(100),
                hpx::experimental::induction(live_out),
                [&v](std::size_t i, std::size_t ind) {
                    HPX_TEST_EQ(ind, std::size_t(0));
                    ++v[i];
                });
            HPX_TEST_EQ(live_out, std::size_t(1));
            HPX_TEST_EQ(v[0], std::size_t(1));
            for (std::size_t i = 1; i != small_dist; ++i)
            {
                HPX_TEST_EQ(v[i], std::size_t(0));
            }
        }
    }

    void test_testing_function_sizing()
    {
        constexpr std::size_t calls = 1000;
        constexpr std::size_t stride = 100;
        constexpr std::size_t distance = (calls - 1) * stride + 1;

        {
            testing_hook_record rec;
            std::vector<std::size_t> v(distance, 0);
            std::size_t live_out = 0;
            auto policy = hpx::execution::par.with(
                testing_recording_parameters(&rec, 10, 495));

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

            for (std::size_t i = 0; i != distance; ++i)
            {
                HPX_TEST_EQ(v[i], (i % stride == 0) ? std::size_t(1) : 0);
            }
        }

        {
            testing_hook_record rec;
            std::vector<std::size_t> v(50, 0);
            auto policy = hpx::execution::par.with(
                testing_recording_parameters(&rec, 5, 10));

            hpx::experimental::for_loop_strided(
                policy, std::size_t(0), std::size_t(50), std::size_t(100),
                [&v](std::size_t i) { ++v[i]; });

            HPX_TEST_EQ(rec.measure_num_tasks, std::size_t(1));
            HPX_TEST_EQ(rec.test_returned_calls, std::size_t(1));
            HPX_TEST(!rec.collect_called);
            HPX_TEST_EQ(v[0], std::size_t(1));
            for (std::size_t i = 1; i != 50; ++i)
            {
                HPX_TEST_EQ(v[i], std::size_t(0));
            }
        }

        {
            testing_hook_record rec;
            auto policy = hpx::execution::par.with(
                testing_recording_parameters(&rec, 10, 495));
            std::vector<hpx::future<void>> workitems;
            std::size_t it = 0;
            std::size_t count = distance;
            std::size_t cores = 0;

            auto shape = detail::get_bulk_iteration_shape(
                policy, workitems, [](std::size_t, std::size_t) {}, it, count,
                cores, stride);

            HPX_TEST_EQ(rec.measure_num_tasks, calls);
            HPX_TEST_EQ(rec.test_returned_calls, std::size_t(10));
            HPX_TEST_EQ(rec.pu_num_tasks, std::size_t(990));
            HPX_TEST_EQ(workitems.size(), std::size_t(1));
            HPX_TEST_EQ(count, distance - 10 * stride);
            HPX_TEST_EQ(it, std::size_t(10) * stride);
            HPX_TEST_EQ(hpx::util::size(shape), std::size_t(2));
        }

        {
            std::vector<std::size_t> v(distance, 0);
            hpx::experimental::for_loop_n_strided(
                hpx::execution::par.with(
                    hpx::execution::experimental::auto_chunk_size(
                        std::chrono::microseconds(200))),
                std::size_t(0), calls, stride,
                [&v](std::size_t i) { ++v[i]; });

            for (std::size_t i = 0; i != distance; ++i)
            {
                HPX_TEST_EQ(v[i], (i % stride == 0) ? std::size_t(1) : 0);
            }
        }
    }

    void test_variable_chunk_sizing()
    {
        constexpr std::size_t calls = 10;
        constexpr std::size_t stride = 100;
        constexpr std::size_t distance = (calls - 1) * stride + 1;

        {
            variable_hook_record rec;
            auto policy = hpx::execution::par.with(
                variable_recording_parameters(&rec, 3));
            std::size_t cores = 0;

            auto shape = detail::get_bulk_iteration_shape_idx_variable(
                policy, std::size_t(0), distance, cores, stride);

            HPX_TEST_EQ(rec.pu_num_tasks, calls);
            HPX_TEST_EQ(rec.max_chunks_num_tasks, calls);
            HPX_TEST_EQ(rec.remaining_calls_seen.size(), std::size_t(3));
            HPX_TEST_EQ(rec.remaining_calls_seen[0], std::size_t(10));
            HPX_TEST_EQ(rec.remaining_calls_seen[1], std::size_t(5));
            HPX_TEST_EQ(rec.remaining_calls_seen[2], std::size_t(2));

            HPX_TEST_EQ(shape.size(), std::size_t(3));
            HPX_TEST_EQ(hpx::get<0>(shape[0]), std::size_t(0));
            HPX_TEST_EQ(hpx::get<1>(shape[0]), std::size_t(500));
            HPX_TEST_EQ(hpx::get<2>(shape[0]), std::size_t(0));
            HPX_TEST_EQ(hpx::get<0>(shape[1]), std::size_t(500));
            HPX_TEST_EQ(hpx::get<1>(shape[1]), std::size_t(300));
            HPX_TEST_EQ(hpx::get<2>(shape[1]), std::size_t(500));
            HPX_TEST_EQ(hpx::get<0>(shape[2]), std::size_t(800));
            HPX_TEST_EQ(hpx::get<1>(shape[2]), std::size_t(101));
            HPX_TEST_EQ(hpx::get<2>(shape[2]), std::size_t(800));
        }

        {
            variable_hook_record rec;
            auto policy = hpx::execution::par.with(
                variable_recording_parameters(&rec, 3));
            std::size_t it = 0;
            std::size_t count = distance;
            std::size_t cores = 0;

            auto shape = detail::get_bulk_iteration_shape_variable(
                policy, it, count, cores, stride);

            HPX_TEST_EQ(count, std::size_t(0));
            HPX_TEST_EQ(it, distance);
            HPX_TEST_EQ(shape.size(), std::size_t(3));
            HPX_TEST_EQ(hpx::get<1>(shape[0]), std::size_t(500));
            HPX_TEST_EQ(hpx::get<1>(shape[1]), std::size_t(300));
            HPX_TEST_EQ(hpx::get<1>(shape[2]), std::size_t(101));
        }

        {
            constexpr std::size_t n = 100;
            constexpr std::size_t dist = (n - 1) * stride + 1;
            std::vector<std::size_t> v(dist, 0);
            std::size_t live_out = 0;

            hpx::experimental::for_loop_n_strided(
                hpx::execution::par.with(
                    hpx::execution::experimental::guided_chunk_size(3)),
                std::size_t(0), n, stride,
                hpx::experimental::induction(live_out),
                [&v, stride](std::size_t i, std::size_t ind) {
                    HPX_TEST_EQ(i / stride, ind);
                    ++v[i];
                });

            HPX_TEST_EQ(live_out, n);
            for (std::size_t i = 0; i != dist; ++i)
            {
                HPX_TEST_EQ(v[i], (i % stride == 0) ? std::size_t(1) : 0);
            }
        }
    }

    void test_partitioner_task_size()
    {
        using hpx::threads::task_size;
        constexpr std::size_t stride = 100;

        {
            std::vector<task_size> sizes;
            std::vector<std::size_t> iterations;
            task_size_recording_executor exec(&sizes, &iterations);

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
            HPX_TEST_EQ(sizes.size(), std::size_t(1));
            HPX_TEST(sizes[0] == task_size::nano);
            HPX_TEST_EQ(iterations[0], std::size_t(50));
        }

        {
            std::vector<task_size> sizes;
            std::vector<std::size_t> iterations;
            task_size_recording_executor exec(&sizes, &iterations);

            hpx::experimental::for_loop_n_strided(
                hpx::execution::par(hpx::execution::task)
                    .on(exec)
                    .with(hpx::execution::experimental::task_size_chunk_size(
                        std::chrono::nanoseconds(2500), 8)),
                std::size_t(0), std::size_t(1000), stride,
                hpx::nano_task([](std::size_t) {}))
                .get();

            HPX_TEST_EQ(sizes.size(), std::size_t(1));
            HPX_TEST(sizes[0] == task_size::small_);
            HPX_TEST_EQ(iterations[0], std::size_t(1000));
        }

        {
            std::vector<task_size> sizes;
            std::vector<std::size_t> iterations;
            task_size_recording_executor exec(&sizes, &iterations);

            hpx::experimental::for_loop_n_strided(
                hpx::execution::par(hpx::execution::task)
                    .on(exec)
                    .with(hpx::execution::experimental::task_size_chunk_size(
                        std::chrono::nanoseconds(2500), 8)),
                std::size_t(0), std::size_t(1000), std::size_t(1),
                hpx::nano_task([](std::size_t) {}))
                .get();

            HPX_TEST_EQ(sizes.size(), std::size_t(1));
            HPX_TEST(sizes[0] == task_size::small_);
            HPX_TEST_EQ(iterations[0], std::size_t(1000));
        }
    }
}    // namespace

int hpx_main()
{
    test_fixed_sizing();
    test_testing_function_sizing();
    test_variable_chunk_sizing();
    test_partitioner_task_size();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
