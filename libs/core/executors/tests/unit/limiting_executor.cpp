//  Copyright (c) 2007-2016 Hartmut Kaiser
//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

// this test launches many tasks continuously using a limiting executor
// some of the tasks will suspend themselves randomly and so new tasks will be
// spawned until the max tasks 'in flight' limit is reached. Once this happens
// no new tasks should be created and the number 'in flight' should remain
// below the limit. We track this using some counters and check that
// at the end of the test, the max counter never exceeded the limit.

// counters we will use to track tasks in flight
using atype = std::atomic<std::int64_t>;
static atype task_1_counter(0);
static atype task_1_total(0);
static atype task_1_max(0);
static std::int64_t const max1 = 110;

///////////////////////////////////////////////////////////////////////////////
//  simple task that can yield at random and increments counters
void test_fn(atype& acnt, atype& atot, atype& amax)
{
    // Increment active task count
    // set the max tasks running (not 100% atomic, but hopefully good enough)
    if (++acnt > amax)
        amax.store(acnt.load());
    ++atot;

    // yield some random amount of times to make the test more realistic
    // this allows other tasks to run and tests if the limiting exec
    // is doing its job
    std::default_random_engine eng;
    std::uniform_int_distribution<std::size_t> idist(10, 50);
    std::size_t loop = idist(eng);
    for (std::size_t i = 0; i < loop; ++i)
    {
        hpx::this_thread::yield();
    }

    // task is completing, decrement active task count
    --acnt;
}

void test_limit()
{
    auto exec1 = hpx::execution::parallel_executor(
        hpx::threads::thread_stacksize::small_);
    //
    bool const block_on_exit = true;
    std::vector<hpx::future<void>> futures;
    // scope block for executor lifetime (block on destruction)
    {
        hpx::execution::experimental::limiting_executor<decltype(exec1)> lexec1(
            exec1, max1 / 2, max1, block_on_exit);

        // run this loop for N seconds and launch as many tasks as we can
        // then check that there were never more than N on a given executor
        bool ok = true;
        auto start = std::chrono::steady_clock::now();
        while (ok)
        {
            futures.push_back(
                hpx::async(lexec1, &test_fn, std::ref(task_1_counter),
                    std::ref(task_1_total), std::ref(task_1_max)));
            ok = (futures.size() < 50000) &&
                (std::chrono::steady_clock::now() - start <
                    std::chrono::milliseconds(500));
        }
        std::cout << "Reached end of launch with futures = " << futures.size()
                  << std::endl;
    }
    // The wrapper releases its slot as the callable returns. The base
    // executor may publish the future's result after that point.
    HPX_TEST_EQ(static_cast<std::size_t>(task_1_total.load()), futures.size());
    HPX_TEST_EQ(task_1_counter.load(), 0);
    hpx::wait_all(futures);

    // the max counters should not exceed the limit set
    // note that as the max set is not actually atomic, a race could allow the limit
    // to be exceeded by the number of threads in the worst case.
    std::cout << "Exec 1 had max " << task_1_max << " (allowed = " << max1
              << ") from a total of " << task_1_total << std::endl;
    HPX_TEST_LTE(task_1_max, max1);
    // if the test fails by a small number, then this would fix it
    // HPX_TEST_LTE(task_1_max, max1 + hpx::get_num_worker_threads());
}

///////////////////////////////////////////////////////////////////////////////
// bulk_async_execute and bulk_then_execute count every element as a task in
// flight. They used to pass their arguments to the base executor in the wrong
// order, and to count a bulk launch up once but down once per element, which
// made wait_all() and the destructor wait forever.
using limiting_parallel_executor =
    hpx::execution::experimental::limiting_executor<
        hpx::execution::parallel_executor>;

// a single task after a bulk launch: it would wait forever if the count of
// tasks in flight didn't drop back to zero
void test_follow_up_task(limiting_parallel_executor& exec)
{
    std::atomic<int> ran{0};
    hpx::async(exec, [&ran] { ++ran; }).get();
    exec.wait_all();
    HPX_TEST_EQ(ran.load(), 1);
}

void test_bulk_async_execute(std::size_t lower, std::size_t upper,
    std::size_t size, bool block_on_destruction)
{
    std::atomic<std::size_t> ran{0};
    {
        hpx::execution::parallel_executor base;
        limiting_parallel_executor exec(
            base, lower, upper, block_on_destruction);

        std::vector<int> const shape(size, 1);
        auto futures = hpx::parallel::execution::bulk_async_execute(
            exec, [&ran](int i) { ran += static_cast<std::size_t>(i); }, shape);
        hpx::wait_all(futures);
        HPX_TEST_EQ(ran.load(), size);

        exec.wait_all();
        test_follow_up_task(exec);
    }    // the destructor waits for the tasks in flight if asked to
    HPX_TEST_EQ(ran.load(), size);
}

void test_bulk_then_execute(
    std::size_t lower, std::size_t upper, std::size_t size)
{
    std::atomic<std::size_t> ran{0};
    {
        hpx::execution::parallel_executor base;
        limiting_parallel_executor exec(base, lower, upper);

        std::vector<int> const shape(size, 1);
        hpx::shared_future<void> predecessor = hpx::make_ready_future();
        auto result = hpx::parallel::execution::bulk_then_execute(
            exec,
            [&ran](int i, hpx::shared_future<void> const& f) {
                HPX_TEST(f.is_ready());
                ran += static_cast<std::size_t>(i);
            },
            shape, predecessor);
        result.get();
        HPX_TEST_EQ(ran.load(), size);

        exec.wait_all();
        test_follow_up_task(exec);
    }
    HPX_TEST_EQ(ran.load(), size);
}

void test_bulk()
{
    // upper above and below the number of elements: a bulk launch with more
    // elements than upper must not wait for its own elements
    for (bool const block : {true, false})
    {
        test_bulk_async_execute(1, 100, 10, block);
        test_bulk_async_execute(1, 3, 20, block);
    }
    test_bulk_then_execute(1, 100, 10);
    test_bulk_then_execute(1, 3, 20);

    // empty shapes launch nothing and leave nothing in flight
    test_bulk_async_execute(1, 100, 0, true);
    test_bulk_then_execute(1, 100, 0);
}

///////////////////////////////////////////////////////////////////////////////
// A task that waits for the number of tasks in flight to drop to the lower
// threshold doesn't count itself while it waits: with a lower threshold of 0
// it would otherwise wait forever.
void test_lower_threshold_zero()
{
    std::atomic<std::size_t> ran{0};
    {
        hpx::execution::parallel_executor base;
        limiting_parallel_executor exec(base, 0, 3);

        // keep the elements of a bulk launch in flight until the gate opens
        hpx::promise<void> gate;
        hpx::shared_future<void> opened = gate.get_future().share();

        std::vector<int> const shape(20, 1);
        auto futures = hpx::parallel::execution::bulk_async_execute(
            exec,
            [&ran, opened](int i) {
                opened.get();
                ran += static_cast<std::size_t>(i);
            },
            shape);

        // a follow-up task, launched while the 20 elements are in flight: it
        // waits for the count to drop to 0
        std::atomic<bool> submitting{false};
        hpx::future<void> follow_up = hpx::async([&] {
            submitting = true;
            hpx::async(exec, [&ran] { ++ran; }).get();
        });
        hpx::util::yield_while([&] { return !submitting.load(); });
        for (int i = 0; i != 100; ++i)
        {
            hpx::this_thread::yield();
        }

        gate.set_value();
        hpx::wait_all(futures);
        follow_up.get();

        exec.wait_all();
    }
    HPX_TEST_EQ(ran.load(), std::size_t(21));
}

///////////////////////////////////////////////////////////////////////////////
// An element of a bulk launch that throws makes the base executor skip the
// elements it hasn't started yet. The tasks in flight counted for them are
// released once the launch is done, so that wait_all(), a follow-up task,
// and the destructor don't wait for them forever.
//
// With all processing units, the other workers may have run all remaining
// elements before the exception is seen. With a single processing unit, one
// worker runs the elements in turn and drops the ones left after the first
// one throws, so some elements are certainly skipped.
hpx::execution::parallel_executor make_base_executor(std::size_t num_cores)
{
    hpx::execution::parallel_executor base;
    if (num_cores == 0)
    {
        return base;
    }
    return hpx::execution::experimental::with_processing_units_count(
        base, num_cores);
}

void test_bulk_exception(std::size_t const num_cores)
{
    std::size_t const size = 20;

    // bulk_async_execute
    {
        std::atomic<std::size_t> ran{0};
        {
            auto base = make_base_executor(num_cores);
            limiting_parallel_executor exec(base, 1, 100);

            std::vector<int> const shape(size, 1);
            auto futures = hpx::parallel::execution::bulk_async_execute(
                exec,
                [&ran](int) {
                    if (ran++ == 0)
                    {
                        throw std::runtime_error("test_bulk_exception");
                    }
                },
                shape);
            // the exception is seen below, through get()
            hpx::wait_all_nothrow(futures);

            // the base executor returns one future or one per element
            bool caught = false;
            auto const get = [&caught](auto& f) {
                try
                {
                    f.get();
                }
                // the base executor reports the exception of an element
                // in an hpx::exception_list
                catch (std::exception const& e)
                {
                    caught = std::string(e.what()).find(
                                 "test_bulk_exception") != std::string::npos;
                }
            };
            // (a generic lambda, so that the branch not taken isn't compiled)
            [&get](auto& fs) {
                if constexpr (hpx::traits::is_future_v<
                                  std::decay_t<decltype(fs)>>)
                {
                    get(fs);
                }
                else
                {
                    for (auto& f : fs)
                    {
                        get(f);
                    }
                }
            }(futures);
            HPX_TEST(caught);
            std::cout << "bulk_async_execute (" << num_cores
                      << " cores): " << ran.load() << " of " << size
                      << " elements ran\n";
            if (num_cores == 1)
            {
                HPX_TEST_LT(ran.load(), size);
            }

            exec.wait_all();
            test_follow_up_task(exec);
        }
        HPX_TEST_LTE(ran.load(), size);
    }

    // bulk_then_execute
    {
        std::atomic<std::size_t> ran{0};
        {
            auto base = make_base_executor(num_cores);
            limiting_parallel_executor exec(base, 1, 100);

            std::vector<int> const shape(size, 1);
            hpx::shared_future<void> predecessor = hpx::make_ready_future();
            auto result = hpx::parallel::execution::bulk_then_execute(
                exec,
                [&ran](int, hpx::shared_future<void> const&) {
                    if (ran++ == 0)
                    {
                        throw std::runtime_error("test_bulk_exception");
                    }
                },
                shape, predecessor);

            bool caught = false;
            try
            {
                result.get();
            }
            catch (std::exception const& e)
            {
                caught = std::string(e.what()).find("test_bulk_exception") !=
                    std::string::npos;
            }
            HPX_TEST(caught);
            std::cout << "bulk_then_execute (" << num_cores
                      << " cores): " << ran.load() << " of " << size
                      << " elements ran\n";
            if (num_cores == 1)
            {
                HPX_TEST_LT(ran.load(), size);
            }

            exec.wait_all();
            test_follow_up_task(exec);
        }
        HPX_TEST_LTE(ran.load(), size);
    }
}

///////////////////////////////////////////////////////////////////////////////
// The future of a bulk launch holds a copy of the function the limiting
// executor wraps around the elements. A completed launch has nothing left to
// release when that copy goes away, so the future may outlive the executor.
void test_bulk_future_outlives_executor()
{
    std::size_t const size = 20;
    std::atomic<std::size_t> ran{0};

    hpx::future<void> then_result;
    {
        std::vector<int> const shape(size, 1);
        hpx::execution::parallel_executor base;

        // bulk_async_execute returns one future or one per element
        auto async_result = [&] {
            limiting_parallel_executor exec(base, 1, 100);
            auto futures = hpx::parallel::execution::bulk_async_execute(
                exec, [&ran](int i) { ran += static_cast<std::size_t>(i); },
                shape);
            hpx::wait_all(futures);

            hpx::shared_future<void> predecessor = hpx::make_ready_future();
            then_result = hpx::parallel::execution::bulk_then_execute(
                exec,
                [&ran](int i, hpx::shared_future<void> const&) {
                    ran += static_cast<std::size_t>(i);
                },
                shape, predecessor);
            then_result.wait();

            return futures;
        }();    // the executor is destroyed here, the futures are not

        HPX_TEST_EQ(ran.load(), 2 * size);
    }    // the futures of bulk_async_execute are destroyed here
    HPX_TEST(then_result.is_ready());
    then_result.get();
}    // the future of bulk_then_execute is destroyed here

///////////////////////////////////////////////////////////////////////////////
struct reject_first_submission
{
    using execution_category = hpx::execution::parallel_execution_tag;
    using executor_parameters_type =
        hpx::execution::parallel_executor::executor_parameters_type;

    template <typename F>
    auto async_execute(F&& f)
    {
        if (reject_)
        {
            reject_ = false;
            throw std::runtime_error("submission rejected");
        }

        // The base executor may copy the wrapper and keep the copy in a future.
        auto copy = f;
        return hpx::async(std::move(copy));
    }

    bool reject_ = true;
};

void test_rejected_submission()
{
    hpx::execution::experimental::limiting_executor<reject_first_submission>
        exec(0, 1, false);

    auto expect_runtime_error = [](auto&& f) {
        HPX_TEST_THROW(f(), std::runtime_error);
    };
    expect_runtime_error([&] { (void) exec.async_execute([] {}); });
    exec.wait_all();
    HPX_TEST_EQ(exec.async_execute([] { return 42; }).get(), 42);
    auto failed =
        exec.async_execute([] { throw std::runtime_error("callable failed"); });
    expect_runtime_error([&] { failed.get(); });
    exec.wait_all();
}

void test_sync_execute()
{
    limiting_parallel_executor const const_exec(0, 1);
    HPX_TEST_EQ(
        hpx::parallel::execution::sync_execute(const_exec, [] { return 42; }),
        42);

    limiting_parallel_executor exec(0, 1);
    HPX_TEST_EQ(
        hpx::parallel::execution::sync_execute(exec, [] { return 43; }), 43);

    bool called = false;
    hpx::parallel::execution::sync_execute(exec, [&] { called = true; });
    HPX_TEST(called);
}

int hpx_main()
{
    test_sync_execute();
    test_rejected_submission();
    test_limit();
    test_bulk();
    test_lower_threshold_zero();
    test_bulk_exception(0);
    test_bulk_exception(1);
    test_bulk_future_outlives_executor();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // By default this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=cores"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
