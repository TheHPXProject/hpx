//  Copyright (c) 2020-2024 Hartmut Kaiser
//  Copyright (c) 2026 Sai Charan Arvapally
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/chrono.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

// This test verifies that all parameters customization points dispatch through
// the executor before potentially being handled by the parameters object.

std::atomic<std::size_t> params_count(0);
std::atomic<std::size_t> exec_count(0);

///////////////////////////////////////////////////////////////////////////////
// get_chunks_size

struct test_executor_get_chunk_size : hpx::execution::parallel_executor
{
    test_executor_get_chunk_size() = default;

    template <typename Parameters>
    std::size_t get_chunk_size(Parameters&&,
        hpx::chrono::steady_duration const&, std::size_t cores,
        std::size_t count) const
    {
        ++exec_count;
        return (count + cores - 1) / cores;
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_get_chunk_size> : std::true_type
{
};

struct test_chunk_size
{
    template <typename Executor>
    std::size_t get_chunk_size(Executor&&, hpx::chrono::steady_duration const&,
        std::size_t cores, std::size_t count) const
    {
        ++params_count;
        return (count + cores - 1) / cores;
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<test_chunk_size>
  : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
void test_get_chunk_size()
{
    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::get_chunk_size(
            test_chunk_size{}, hpx::execution::par.executor(), 1, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::get_chunk_size(test_chunk_size{},
            hpx::execution::par.executor(), hpx::chrono::null_duration, 1, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::get_chunk_size(
            test_chunk_size{}, test_executor_get_chunk_size{}, 1, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::get_chunk_size(
            hpx::execution::par.parameters(), test_executor_get_chunk_size{},
            hpx::chrono::null_duration, 1, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::get_chunk_size(
            hpx::execution::par.parameters(), test_executor_get_chunk_size{}, 1,
            1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }
}

///////////////////////////////////////////////////////////////////////////////
// measure_iteration

struct test_executor_measure_iteration : hpx::execution::parallel_executor
{
    test_executor_measure_iteration() = default;

    template <typename Parameters, typename F>
    auto measure_iteration(Parameters&&, F&&, std::size_t) const
    {
        ++exec_count;
        return hpx::chrono::null_duration;
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_measure_iteration> : std::true_type
{
};

struct test_measure_iteration
{
    template <typename Executor, typename F>
    auto measure_iteration(Executor&&, F&&, std::size_t)
    {
        ++params_count;
        return hpx::chrono::null_duration;
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<
    test_measure_iteration> : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
void test_get_measure_iteration()
{
    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::measure_iteration(
            test_measure_iteration{}, hpx::execution::par.executor(),
            [](std::size_t) { return 0; }, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::measure_iteration(
            hpx::execution::par.parameters(), test_executor_measure_iteration{},
            [](std::size_t) { return 0; }, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::measure_iteration(
            test_measure_iteration{}, test_executor_measure_iteration{},
            [](std::size_t) { return 0; }, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }
}

///////////////////////////////////////////////////////////////////////////////
// maximal_number_of_chunks

struct test_executor_maximal_number_of_chunks
  : hpx::execution::parallel_executor
{
    test_executor_maximal_number_of_chunks() = default;

    template <typename Parameters>
    std::size_t maximal_number_of_chunks(
        Parameters&&, std::size_t, std::size_t num_tasks) const
    {
        ++exec_count;
        return num_tasks;
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_maximal_number_of_chunks> : std::true_type
{
};

struct test_number_of_chunks
{
    template <typename Executor>
    std::size_t maximal_number_of_chunks(
        Executor&&, std::size_t, std::size_t num_tasks) const
    {
        ++params_count;
        return num_tasks;
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<
    test_number_of_chunks> : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
void test_maximal_number_of_chunks()
{
    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::maximal_number_of_chunks(
            test_number_of_chunks{}, hpx::execution::par.executor(), 1, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::maximal_number_of_chunks(
            hpx::execution::par.parameters(),
            test_executor_maximal_number_of_chunks{}, 1, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::maximal_number_of_chunks(
            test_number_of_chunks{}, test_executor_maximal_number_of_chunks{},
            1, 1);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }
}

///////////////////////////////////////////////////////////////////////////////
// reset_thread_distribution

struct test_executor_reset_thread_distribution
  : hpx::execution::parallel_executor
{
    test_executor_reset_thread_distribution() = default;

    template <typename Parameters>
    void reset_thread_distribution(Parameters&&) const
    {
        ++exec_count;
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_reset_thread_distribution> : std::true_type
{
};

struct test_thread_distribution
{
    template <typename Executor>
    void reset_thread_distribution(Executor&&)
    {
        ++params_count;
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<
    test_thread_distribution> : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
void test_reset_thread_distribution()
{
    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::reset_thread_distribution(
            test_thread_distribution{}, hpx::execution::par.executor());

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::reset_thread_distribution(
            hpx::execution::par.parameters(),
            test_executor_reset_thread_distribution{});

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::reset_thread_distribution(
            test_thread_distribution{},
            test_executor_reset_thread_distribution{});

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }
}

///////////////////////////////////////////////////////////////////////////////
// processing_units_count

struct test_executor_processing_units_count : hpx::execution::parallel_executor
{
    test_executor_processing_units_count() = default;
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_processing_units_count> : std::true_type
{
};

struct test_processing_units
{
    template <typename Executor>
    std::size_t processing_units_count(Executor&&,
        hpx::chrono::steady_duration const& = hpx::chrono::null_duration,
        std::size_t = 0) const
    {
        ++params_count;
        return 1;
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<
    test_processing_units> : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
void test_processing_units_count()
{
    {
        params_count = 0;

        hpx::execution::experimental::processing_units_count(
            test_processing_units{}, hpx::execution::parallel_executor());

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::processing_units_count(
            test_processing_units{}, test_executor_processing_units_count{},
            hpx::chrono::null_duration, 0);

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;

        auto p = hpx::execution::experimental::with_processing_units_count(
            hpx::execution::par, 2);

        std::size_t const num_cores =
            hpx::execution::experimental::processing_units_count(
                test_processing_units{}, p.executor());

        HPX_TEST_EQ(num_cores, static_cast<std::size_t>(1));
        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
    }

    {
        hpx::execution::experimental::num_cores nc(2);
        auto p = hpx::execution::experimental::with_processing_units_count(
            hpx::execution::par, nc);

        std::size_t const num_cores =
            hpx::execution::experimental::processing_units_count(
                hpx::execution::experimental::null_parameters, p.executor(),
                hpx::chrono::null_duration, 0);

        HPX_TEST_EQ(num_cores, static_cast<std::size_t>(2));
    }

    {
        auto p = hpx::execution::experimental::with_processing_units_count(
            hpx::execution::par, 2);

        std::size_t const num_cores =
            hpx::execution::experimental::processing_units_count(p);

        HPX_TEST_EQ(num_cores, static_cast<std::size_t>(2));
    }
}

///////////////////////////////////////////////////////////////////////////////
// mark_begin_execution, mark_end_of_scheduling, mark_end_execution

struct test_executor_begin_end : hpx::execution::parallel_executor
{
    test_executor_begin_end() = default;

    template <typename Parameters>
    void mark_begin_execution(Parameters&&) const
    {
        ++exec_count;
    }

    template <typename Parameters>
    void mark_end_of_scheduling(Parameters&&) const
    {
        ++exec_count;
    }

    template <typename Parameters>
    void mark_end_execution(Parameters&&) const
    {
        ++exec_count;
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_begin_end> : std::true_type
{
};

struct test_begin_end
{
    template <typename Executor>
    void mark_begin_execution(Executor&&)
    {
        ++params_count;
    }

    template <typename Executor>
    void mark_end_of_scheduling(Executor&&)
    {
        ++params_count;
    }

    template <typename Executor>
    void mark_end_execution(Executor&&)
    {
        ++params_count;
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<test_begin_end>
  : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
void test_mark_begin_execution()
{
    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_begin_execution(
            test_begin_end{}, hpx::execution::par.executor());

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_begin_execution(
            hpx::execution::par.parameters(), test_executor_begin_end{});

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_begin_execution(
            test_begin_end{}, test_executor_begin_end{});

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }
}

void test_mark_end_of_scheduling()
{
    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_end_of_scheduling(
            test_begin_end{}, hpx::execution::par.executor());

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_end_of_scheduling(
            hpx::execution::par.parameters(), test_executor_begin_end{});

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_end_of_scheduling(
            test_begin_end{}, test_executor_begin_end{});

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }
}

void test_mark_end_execution()
{
    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_end_execution(
            test_begin_end{}, hpx::execution::par.executor());

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(1));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_end_execution(
            hpx::execution::par.parameters(), test_executor_begin_end{});

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    {
        params_count = 0;
        exec_count = 0;

        hpx::execution::experimental::mark_end_execution(
            test_begin_end{}, test_executor_begin_end{});

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }
}

///////////////////////////////////////////////////////////////////////////////
// runs_on_one_core

// not derived from parallel_executor, whose query(runs_on_one_core_t, ...)
// would be used instead of the member
struct test_executor_runs_on_one_core
{
    template <typename Parameters>
    bool runs_on_one_core(Parameters&&, hpx::chrono::steady_duration const&,
        std::size_t) const noexcept
    {
        ++exec_count;
        return true;
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_runs_on_one_core> : std::true_type
{
};

// an executor that chooses the number of cores of a loop itself, without
// asking the parameters
struct test_executor_own_cores
{
    template <typename Parameters>
        requires(hpx::executor_parameters<Parameters>)
    std::size_t query(hpx::execution::experimental::processing_units_count_t,
        Parameters&&,
        hpx::chrono::steady_duration const& = hpx::chrono::null_duration,
        std::size_t = 0) const
    {
        ++exec_count;
        return 4;
    }
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_own_cores> : std::true_type
{
};

// the same, with a query that can be called on lvalues only
struct test_executor_own_cores_lvalue
{
    template <typename Parameters>
        requires(hpx::executor_parameters<Parameters>)
    std::size_t query(hpx::execution::experimental::processing_units_count_t,
        Parameters&&,
        hpx::chrono::steady_duration const& = hpx::chrono::null_duration,
        std::size_t = 0) const&
    {
        ++exec_count;
        return 4;
    }

    template <typename Parameters>
        requires(hpx::executor_parameters<Parameters>)
    std::size_t query(hpx::execution::experimental::processing_units_count_t,
        Parameters&&,
        hpx::chrono::steady_duration const& = hpx::chrono::null_duration,
        std::size_t = 0) const&& = delete;
};

template <>
struct hpx::execution::experimental::is_two_way_executor<
    test_executor_own_cores_lvalue> : std::true_type
{
};

// runs_on_one_core tells what processing_units_count would choose, so a
// parameters object exposing it exposes that as well
struct test_one_core
{
    template <typename Executor>
    bool runs_on_one_core(Executor&&, hpx::chrono::steady_duration const&,
        std::size_t num_tasks) const noexcept
    {
        ++params_count;
        return num_tasks < 100;
    }

    template <typename Executor>
    std::size_t processing_units_count(Executor&&,
        hpx::chrono::steady_duration const&, std::size_t num_tasks) const
    {
        return num_tasks < 100 ? 1 : 4;
    }

    template <typename Executor>
    std::size_t get_chunk_size(Executor&&, hpx::chrono::steady_duration const&,
        std::size_t cores, std::size_t num_tasks) const
    {
        return (num_tasks + cores - 1) / cores;
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<test_one_core>
  : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
void test_runs_on_one_core()
{
    namespace ex = hpx::execution::experimental;

    // the parameters object tells
    {
        params_count = 0;
        exec_count = 0;

        HPX_TEST(ex::runs_on_one_core(test_one_core{},
            hpx::execution::par.executor(), hpx::chrono::null_duration, 10));
        HPX_TEST(!ex::runs_on_one_core(test_one_core{},
            hpx::execution::par.executor(), hpx::chrono::null_duration, 100));

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(2));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    // the executor tells first
    {
        params_count = 0;
        exec_count = 0;

        HPX_TEST(ex::runs_on_one_core(test_one_core{},
            test_executor_runs_on_one_core{}, hpx::chrono::null_duration, 100));

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(1));
    }

    // the executor chooses the number of cores itself: its choice is used,
    // the parameters aren't asked
    {
        params_count = 0;
        exec_count = 0;

        HPX_TEST(!ex::runs_on_one_core(test_one_core{},
            test_executor_own_cores{}, hpx::chrono::null_duration, 10));

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    // the same for an executor whose query can be called on lvalues only,
    // as the loops call it
    {
        params_count = 0;
        exec_count = 0;

        static_assert(ex::has_query_v<test_executor_own_cores_lvalue&,
            ex::processing_units_count_t, test_one_core&,
            hpx::chrono::steady_duration const&, std::size_t>);
        static_assert(!ex::has_query_v<test_executor_own_cores_lvalue,
            ex::processing_units_count_t, test_one_core&,
            hpx::chrono::steady_duration const&, std::size_t>);

        test_executor_own_cores_lvalue const exec;
        HPX_TEST(!ex::runs_on_one_core(
            test_one_core{}, exec, hpx::chrono::null_duration, 10));
        HPX_TEST(!ex::runs_on_one_core(test_one_core{},
            test_executor_own_cores_lvalue{}, hpx::chrono::null_duration, 10));

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    // the sequenced and fork-join executors let the parameters tell, as the
    // parallel executor does
    {
        params_count = 0;
        exec_count = 0;

        HPX_TEST(ex::runs_on_one_core(test_one_core{},
            hpx::execution::seq.executor(), hpx::chrono::null_duration, 10));
        HPX_TEST(ex::runs_on_one_core(test_one_core{}, ex::fork_join_executor{},
            hpx::chrono::null_duration, 10));

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(2));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    // neither tells: the default, false
    {
        params_count = 0;
        exec_count = 0;

        HPX_TEST(!ex::runs_on_one_core(test_thread_distribution{},
            hpx::execution::par.executor(), hpx::chrono::null_duration, 1));

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(0));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    // a reference to the parameters object, and the parameters object joined
    // with another one
    {
        params_count = 0;
        exec_count = 0;

        test_one_core params;
        HPX_TEST(ex::runs_on_one_core(std::ref(params),
            hpx::execution::par.executor(), hpx::chrono::null_duration, 10));
        HPX_TEST(ex::runs_on_one_core(
            ex::join_executor_parameters(params, test_thread_distribution{}),
            hpx::execution::par.executor(), hpx::chrono::null_duration, 10));
        HPX_TEST(ex::runs_on_one_core(
            ex::join_executor_parameters(
                std::ref(params), test_thread_distribution{}),
            hpx::execution::par.executor(), hpx::chrono::null_duration, 10));

        HPX_TEST_EQ(params_count, static_cast<std::size_t>(3));
        HPX_TEST_EQ(exec_count, static_cast<std::size_t>(0));
    }

    // num_cores tells whether a loop gets one core, joined with a parameters
    // object that chooses its chunks as well (a loop on one core runs as one
    // chunk)
    {
        auto const exec = hpx::execution::par.executor();
        auto const d = hpx::chrono::null_duration;

        HPX_TEST(ex::runs_on_one_core(ex::num_cores(1), exec, d, 1000));
        HPX_TEST(!ex::runs_on_one_core(ex::num_cores(2), exec, d, 1000));
        HPX_TEST(ex::runs_on_one_core(
            ex::num_cores(1), hpx::execution::seq.executor(), d, 1000));
        HPX_TEST(ex::runs_on_one_core(
            ex::num_cores(1), ex::fork_join_executor{}, d, 1000));
        HPX_TEST(
            ex::runs_on_one_core(ex::join_executor_parameters(ex::num_cores(1),
                                     ex::static_chunk_size(10)),
                exec, d, 1000));
        HPX_TEST(
            !ex::runs_on_one_core(ex::join_executor_parameters(ex::num_cores(2),
                                      ex::static_chunk_size(10)),
                exec, d, 1000));
    }
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    test_get_chunk_size();
    test_get_measure_iteration();
    test_maximal_number_of_chunks();
    test_reset_thread_distribution();
    test_processing_units_count();
    test_runs_on_one_core();
    test_mark_begin_execution();
    test_mark_end_of_scheduling();
    test_mark_end_execution();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // By default, this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
