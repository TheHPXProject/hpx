//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The bulk operations of thread_pool_scheduler complete once all of their
// chunks are done. A chunk that throws counts as done, and the chunks left in
// the queue of the worker that threw are skipped, while the other workers go
// on, so that several exceptions can be reported. A worker task that starts
// after the operation has completed must not touch its operation state, which
// may already be gone.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ex = hpx::execution::experimental;
namespace tt = hpx::this_thread::experimental;

constexpr std::size_t num_elements = 10007;

// Runs f and returns the number of exceptions it reported, all of which are
// expected to be std::runtime_error.
template <typename F>
std::size_t count_exceptions(F&& f)
{
    try
    {
        f();
    }
    catch (hpx::exception_list const& el)
    {
        for (std::exception_ptr const& e : el)
        {
            HPX_TEST_THROW(std::rethrow_exception(e), std::runtime_error);
        }
        return el.size();
    }
    return 0;
}

// Calls f(i) for each element, through bulk_unchunked and through
// bulk_chunked.
template <typename F>
void bulk_unchunked(F f)
{
    tt::sync_wait(ex::schedule(ex::thread_pool_scheduler{}) |
        ex::bulk_unchunked(ex::par, num_elements, f));
}

template <typename F>
void bulk_chunked(F f)
{
    tt::sync_wait(ex::schedule(ex::thread_pool_scheduler{}) |
        ex::bulk_chunked(ex::par, num_elements,
            [f](std::size_t const begin, std::size_t const end) {
                for (std::size_t i = begin; i != end; ++i)
                {
                    f(i);
                }
            }));
}

// Elements for which throws returns true throw, from the ranges of several
// workers. Each worker stops at its first exception, so there is at least one
// and at most one per worker.
template <typename Throws>
void test_exceptions(Throws throws)
{
    std::size_t const num_workers = hpx::get_num_worker_threads();

    auto f = [&](std::size_t i) {
        if (throws(i))
            throw std::runtime_error("bulk_completion_scheduler");
    };

    std::size_t n = count_exceptions([&] { bulk_unchunked(f); });
    HPX_TEST(n >= 1 && n <= num_workers);

    n = count_exceptions([&] { bulk_chunked(f); });
    HPX_TEST(n >= 1 && n <= num_workers);
}

// Every element throws, but the first one waits until a second one throws as
// well, so that at least two workers report an exception. While it waits it
// yields (for at most ten seconds), so that its worker can run the task of
// another worker; any other worker that runs a chunk throws as well.
void test_exceptions_from_two_workers()
{
    std::size_t const num_workers = hpx::get_num_worker_threads();
    if (num_workers < 2)
        return;

    std::atomic<std::size_t> throwing(0);

    auto f = [&](std::size_t) {
        if (++throwing == 1)
        {
            auto const deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (throwing.load() < 2 &&
                std::chrono::steady_clock::now() < deadline)
            {
                hpx::this_thread::yield();
            }
        }
        throw std::runtime_error("bulk_completion_scheduler");
    };

    std::size_t n = count_exceptions([&] { bulk_unchunked(f); });
    HPX_TEST(n >= 2 && n <= num_workers);

    throwing = 0;
    n = count_exceptions([&] { bulk_chunked(f); });
    HPX_TEST(n >= 2 && n <= num_workers);
}

// Without exceptions, every element runs exactly once.
void test_all_elements_run()
{
    std::vector<std::atomic<int>> calls(num_elements);
    auto f = [&](std::size_t i) { ++calls[i]; };

    bulk_unchunked(f);
    bulk_chunked(f);
    for (auto const& c : calls)
    {
        HPX_TEST_EQ(c.load(), 2);
    }
}

// One worker is kept busy for the whole bulk operation. The other workers take
// its chunks, so the operation completes before that worker is released. The
// operation is started detached, so its operation state is destroyed when it
// completes; the task of the busy worker runs only after that.
void test_busy_worker()
{
    std::size_t const num_workers = hpx::get_num_worker_threads();
    if (num_workers < 2)
        return;

    std::size_t const busy_worker =
        (hpx::get_worker_thread_num() + 1) % num_workers;
    std::atomic<bool> started(false);
    std::atomic<bool> release(false);

    // Spin without yielding, so the worker can't run anything else. A hint
    // alone could let another worker steal the task before it starts, bound
    // threads are never stolen (launch::task: never run the thread inline).
    auto const busy_policy =
        hpx::launch::task_policy(hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(busy_worker)));
    hpx::future<void> busy = hpx::async(busy_policy, [&] {
        HPX_TEST_EQ(hpx::get_worker_thread_num(), busy_worker);
        started = true;
        while (!release.load())
        {
        }
    });
    while (!started.load())
    {
        hpx::this_thread::yield();
    }

    std::atomic<std::size_t> calls(0);
    std::atomic<bool> done(false);

    // Start the HPX bulk sender on the current worker. A separately queued
    // predecessor can get stuck on the busy worker before submitting bulk.
    auto const scheduler = ex::with_priority(
        ex::thread_pool_scheduler{}, hpx::threads::thread_priority::bound);
    auto bulk = ex::get_domain(scheduler).transform_sender(ex::set_value,
        ex::bulk_unchunked(
            ex::just(), ex::par, num_elements, [&](std::size_t) { ++calls; }),
        ex::prop(ex::get_scheduler, scheduler));
    ex::start_detached(std::move(bulk) | ex::then([&] { done = true; }));

    // Poll instead of suspending: a suspended thread may be resumed on the
    // busy worker, where nothing else runs until it is released.
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!done.load() && std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::yield();
    }
    HPX_TEST(done.load());
    HPX_TEST_EQ(calls.load(), num_elements);

    // Let the busy worker run the task it was given after the operation and
    // its operation state are gone.
    release = true;
    busy.get();
    HPX_TEST(hpx::local::termination_detection(std::chrono::seconds(10)));
    HPX_TEST_EQ(calls.load(), num_elements);
}

void test_bulk_shape_limits()
{
    constexpr std::uint64_t max_size =
        (std::numeric_limits<std::uint32_t>::max)();

    // Chunked bulk can exercise the maximum shape without visiting each item.
    for (std::uint64_t size :
        {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{1024}, max_size})
    {
        std::atomic<std::uint64_t> processed{0};
        tt::sync_wait(ex::schedule(ex::thread_pool_scheduler{}) |
            ex::bulk_chunked(
                ex::par, size, [&](std::uint64_t begin, std::uint64_t end) {
                    HPX_TEST_LT(begin, end);
                    HPX_TEST_LTE(end, size);
                    processed += end - begin;
                }));
        HPX_TEST_EQ(processed.load(), size);
    }

    auto const valid_size =
        ex::detail::checked_bulk_scheduler_shape_size(max_size);
    HPX_TEST_EQ(valid_size, static_cast<std::uint32_t>(max_size));

    auto const chunked_size =
        ex::detail::get_bulk_scheduler_chunk_size_chunked(1, valid_size);
    HPX_TEST_EQ(chunked_size, valid_size);
    HPX_TEST_EQ(
        ex::detail::get_bulk_scheduler_num_chunks(valid_size, chunked_size),
        std::uint32_t{1});

    auto const unchunked_size =
        ex::detail::get_bulk_scheduler_chunk_size(1, valid_size);
    HPX_TEST_EQ(
        ex::detail::get_bulk_scheduler_num_chunks(valid_size, unchunked_size),
        std::uint32_t{8});

    // The completion counter reserves one count for task dispatch.
    // UINT32_MAX chunks would overflow that extra count.
    bool chunk_overflow_caught = false;
    try
    {
        (void) ex::detail::get_bulk_scheduler_num_chunks(
            valid_size, std::uint32_t{1});
    }
    catch (hpx::exception const& e)
    {
        chunk_overflow_caught = e.get_error() == hpx::error::length_error;
    }
    HPX_TEST(chunk_overflow_caught);

    HPX_TEST_EQ(
        ex::detail::get_bulk_scheduler_num_chunks(valid_size, std::uint32_t{2}),
        std::uint32_t{2147483648u});

    HPX_TEST_EQ(
        ex::detail::get_bulk_scheduler_num_chunks(valid_size, valid_size),
        std::uint32_t{1});

    for (std::uint64_t size : {max_size + 1, max_size + 2})
    {
        std::atomic<bool> invoked{false};
        bool caught = false;
        try
        {
            tt::sync_wait(ex::schedule(ex::thread_pool_scheduler{}) |
                ex::bulk_chunked(ex::par, size,
                    [&](std::uint64_t, std::uint64_t) { invoked = true; }));
        }
        catch (hpx::exception const& e)
        {
            caught = e.get_error() == hpx::error::length_error;
        }
        HPX_TEST(caught);
        HPX_TEST(!invoked.load());
    }
}

int hpx_main()
{
    test_all_elements_run();

    // a few elements in the range of each worker throw
    test_exceptions([](std::size_t i) { return i % 997 == 0; });

    // every element throws
    test_exceptions([](std::size_t) { return true; });

    test_exceptions_from_two_workers();

    // Only schedulers with bound queues that take work from a busy worker. The
    // local scheduler has no bound queues, it may move the busy task, the
    // static schedulers don't steal, and the work-requesting schedulers need
    // the busy worker to answer the steal requests.
    std::string const scheduler = hpx::get_config_entry("hpx.scheduler", "");
    bool const supports_busy_worker = scheduler.starts_with("local-priority") ||
        scheduler.starts_with("abp-priority") || scheduler == "shared-priority";
    if (supports_busy_worker)
    {
        test_busy_worker();
    }

    test_bulk_shape_limits();

    if (supports_busy_worker)
    {
        test_busy_worker();
    }

    // the runtime still works after the late tasks
    test_all_elements_run();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
