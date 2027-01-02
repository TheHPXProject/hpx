// (C) Copyright 2006-7 Anthony Williams
//  Copyright (c) 2015-2022 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/shared_mutex.hpp>
#include <hpx/thread.hpp>

#include <hpx/modules/async_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <vector>

#include "shared_mutex_locking_thread.hpp"
#include "thread_group.hpp"

#define CHECK_LOCKED_VALUE_EQUAL(mutex_name, value, expected_value)            \
    {                                                                          \
        std::unique_lock<hpx::mutex> lock(mutex_name);                         \
        HPX_TEST_EQ(value, expected_value);                                    \
    }

void test_multiple_readers()
{
    using shared_mutex_type = hpx::shared_mutex;
    using mutex_type = hpx::mutex;

    constexpr unsigned number_of_threads = 10;

    test::thread_group pool;

    unsigned max_simultaneous_running = 0;
    mutex_type unblocked_count_mutex;
    mutex_type finish_mutex;
    std::unique_lock<mutex_type> finish_lock(finish_mutex);

    try
    {
        hpx::shared_mutex rw_mutex;
        unsigned unblocked_count = 0;
        unsigned simultaneous_running_count = 0;
        hpx::condition_variable unblocked_condition;

        for (unsigned i = 0; i != number_of_threads; ++i)
        {
            pool.create_thread(
                test::locking_thread<std::shared_lock<shared_mutex_type>>(
                    rw_mutex, unblocked_count, unblocked_count_mutex,
                    unblocked_condition, finish_mutex,
                    simultaneous_running_count, max_simultaneous_running));
        }

        {
            std::unique_lock<mutex_type> lk(unblocked_count_mutex);
            // NOLINTNEXTLINE(bugprone-infinite-loop)
            while (unblocked_count < number_of_threads)
            {
                unblocked_condition.wait(lk);
            }
        }

        CHECK_LOCKED_VALUE_EQUAL(
            unblocked_count_mutex, unblocked_count, number_of_threads);

        finish_lock.unlock();
        pool.join_all();
    }
    catch (...)
    {
        pool.interrupt_all();
        pool.join_all();
        HPX_TEST(false);
    }

    CHECK_LOCKED_VALUE_EQUAL(
        unblocked_count_mutex, max_simultaneous_running, number_of_threads);
}

void test_only_one_writer_permitted()
{
    using shared_mutex_type = hpx::shared_mutex;
    using mutex_type = hpx::mutex;

    constexpr unsigned number_of_threads = 10;

    test::thread_group pool;

    unsigned unblocked_count = 0;
    unsigned max_simultaneous_running = 0;
    mutex_type unblocked_count_mutex;
    mutex_type finish_mutex;
    std::unique_lock<mutex_type> finish_lock(finish_mutex);

    try
    {
        hpx::shared_mutex rw_mutex;
        unsigned simultaneous_running_count = 0;
        hpx::condition_variable unblocked_condition;

        for (unsigned i = 0; i != number_of_threads; ++i)
        {
            pool.create_thread(
                test::locking_thread<std::unique_lock<shared_mutex_type>>(
                    rw_mutex, unblocked_count, unblocked_count_mutex,
                    unblocked_condition, finish_mutex,
                    simultaneous_running_count, max_simultaneous_running));
        }

        hpx::this_thread::sleep_for(std::chrono::seconds(1));

        CHECK_LOCKED_VALUE_EQUAL(unblocked_count_mutex, unblocked_count, 1u);

        finish_lock.unlock();
        pool.join_all();
    }
    catch (...)
    {
        pool.interrupt_all();
        pool.join_all();
        HPX_TEST(false);
    }

    CHECK_LOCKED_VALUE_EQUAL(
        unblocked_count_mutex, unblocked_count, number_of_threads);
    CHECK_LOCKED_VALUE_EQUAL(
        unblocked_count_mutex, max_simultaneous_running, 1u);
}

void test_reader_blocks_writer()
{
    using shared_mutex_type = hpx::shared_mutex;
    using mutex_type = hpx::mutex;

    test::thread_group pool;

    unsigned unblocked_count = 0;
    unsigned max_simultaneous_running = 0;
    mutex_type unblocked_count_mutex;
    mutex_type finish_mutex;
    std::unique_lock<mutex_type> finish_lock(finish_mutex);

    try
    {
        hpx::shared_mutex rw_mutex;
        unsigned simultaneous_running_count = 0;
        hpx::condition_variable unblocked_condition;

        pool.create_thread(
            test::locking_thread<std::shared_lock<shared_mutex_type>>(rw_mutex,
                unblocked_count, unblocked_count_mutex, unblocked_condition,
                finish_mutex, simultaneous_running_count,
                max_simultaneous_running));

        {
            std::unique_lock<mutex_type> lk(unblocked_count_mutex);
            // NOLINTNEXTLINE(bugprone-infinite-loop)
            while (unblocked_count < 1)
            {
                unblocked_condition.wait(lk);
            }
        }

        CHECK_LOCKED_VALUE_EQUAL(unblocked_count_mutex, unblocked_count, 1u);

        pool.create_thread(
            test::locking_thread<std::unique_lock<shared_mutex_type>>(rw_mutex,
                unblocked_count, unblocked_count_mutex, unblocked_condition,
                finish_mutex, simultaneous_running_count,
                max_simultaneous_running));

        hpx::this_thread::sleep_for(std::chrono::seconds(1));

        CHECK_LOCKED_VALUE_EQUAL(unblocked_count_mutex, unblocked_count, 1u);

        finish_lock.unlock();
        pool.join_all();
    }
    catch (...)
    {
        pool.interrupt_all();
        pool.join_all();
        HPX_TEST(false);
    }

    CHECK_LOCKED_VALUE_EQUAL(unblocked_count_mutex, unblocked_count, 2u);
    CHECK_LOCKED_VALUE_EQUAL(
        unblocked_count_mutex, max_simultaneous_running, 1u);
}

void test_unlocking_writer_unblocks_all_readers()
{
    using shared_mutex_type = hpx::shared_mutex;
    using mutex_type = hpx::mutex;

    test::thread_group pool;

    hpx::shared_mutex rw_mutex;
    std::unique_lock<hpx::shared_mutex> write_lock(rw_mutex);
    unsigned max_simultaneous_running = 0;
    mutex_type unblocked_count_mutex;
    mutex_type finish_mutex;
    std::unique_lock<mutex_type> finish_lock(finish_mutex);

    constexpr unsigned reader_count = 10;

    try
    {
        unsigned unblocked_count = 0;
        unsigned simultaneous_running_count = 0;
        hpx::condition_variable unblocked_condition;

        for (unsigned i = 0; i != reader_count; ++i)
        {
            pool.create_thread(
                test::locking_thread<std::shared_lock<shared_mutex_type>>(
                    rw_mutex, unblocked_count, unblocked_count_mutex,
                    unblocked_condition, finish_mutex,
                    simultaneous_running_count, max_simultaneous_running));
        }

        hpx::this_thread::sleep_for(std::chrono::seconds(1));

        CHECK_LOCKED_VALUE_EQUAL(unblocked_count_mutex, unblocked_count, 0u);

        write_lock.unlock();

        {
            std::unique_lock<mutex_type> lk(unblocked_count_mutex);
            // NOLINTNEXTLINE(bugprone-infinite-loop)
            while (unblocked_count < reader_count)
            {
                unblocked_condition.wait(lk);
            }
        }

        CHECK_LOCKED_VALUE_EQUAL(
            unblocked_count_mutex, unblocked_count, reader_count);

        finish_lock.unlock();
        pool.join_all();
    }
    catch (...)
    {
        pool.interrupt_all();
        pool.join_all();
        HPX_TEST(false);
    }

    CHECK_LOCKED_VALUE_EQUAL(
        unblocked_count_mutex, max_simultaneous_running, reader_count);
}

void test_unlocking_last_reader_only_unblocks_one_writer()
{
    using shared_mutex_type = hpx::shared_mutex;
    using mutex_type = hpx::mutex;

    test::thread_group pool;

    unsigned unblocked_count = 0;
    unsigned max_simultaneous_readers = 0;
    unsigned max_simultaneous_writers = 0;
    mutex_type unblocked_count_mutex;
    mutex_type finish_reading_mutex;
    std::unique_lock<mutex_type> finish_reading_lock(finish_reading_mutex);
    mutex_type finish_writing_mutex;
    std::unique_lock<mutex_type> finish_writing_lock(finish_writing_mutex);

    constexpr unsigned reader_count = 10;
    constexpr unsigned writer_count = 10;

    try
    {
        hpx::shared_mutex rw_mutex;
        unsigned simultaneous_running_readers = 0;
        unsigned simultaneous_running_writers = 0;
        hpx::condition_variable unblocked_condition;

        for (unsigned i = 0; i != reader_count; ++i)
        {
            pool.create_thread(
                test::locking_thread<std::shared_lock<shared_mutex_type>>(
                    rw_mutex, unblocked_count, unblocked_count_mutex,
                    unblocked_condition, finish_reading_mutex,
                    simultaneous_running_readers, max_simultaneous_readers));
        }

        hpx::this_thread::sleep_for(std::chrono::seconds(1));

        for (unsigned i = 0; i != writer_count; ++i)
        {
            pool.create_thread(
                test::locking_thread<std::unique_lock<shared_mutex_type>>(
                    rw_mutex, unblocked_count, unblocked_count_mutex,
                    unblocked_condition, finish_writing_mutex,
                    simultaneous_running_writers, max_simultaneous_writers));
        }

        {
            std::unique_lock<mutex_type> lk(unblocked_count_mutex);
            // NOLINTNEXTLINE(bugprone-infinite-loop)
            while (unblocked_count < reader_count)
            {
                unblocked_condition.wait(lk);
            }
        }

        hpx::this_thread::sleep_for(std::chrono::seconds(1));

        CHECK_LOCKED_VALUE_EQUAL(
            unblocked_count_mutex, unblocked_count, reader_count);

        finish_reading_lock.unlock();

        {
            std::unique_lock<mutex_type> lk(unblocked_count_mutex);
            // NOLINTNEXTLINE(bugprone-infinite-loop)
            while (unblocked_count < (reader_count + 1))
            {
                unblocked_condition.wait(lk);
            }
        }

        CHECK_LOCKED_VALUE_EQUAL(
            unblocked_count_mutex, unblocked_count, reader_count + 1);

        finish_writing_lock.unlock();
        pool.join_all();
    }
    catch (...)
    {
        pool.interrupt_all();
        pool.join_all();
        HPX_TEST(false);
    }

    CHECK_LOCKED_VALUE_EQUAL(
        unblocked_count_mutex, unblocked_count, reader_count + writer_count);
    CHECK_LOCKED_VALUE_EQUAL(
        unblocked_count_mutex, max_simultaneous_readers, reader_count);
    CHECK_LOCKED_VALUE_EQUAL(
        unblocked_count_mutex, max_simultaneous_writers, 1u);
}

// Exercises try_lock(), lock(), try_lock_shared(), try_lock_upgrade(), and
// try_unlock_shared_and_lock() concurrently under contention. Note that on x86
// this test passes even without the acq_rel fix in shared_mutex_data::set_state
// because every CAS instruction acts as a full memory barrier there; the
// missing acquire ordering on CAS retry can only manifest on weakly ordered
// architectures (such as ARM64) or under ThreadSanitizer, and only when a CAS
// is actually retried.
void test_contention_visibility()
{
    constexpr std::size_t num_writers = 2;
    constexpr std::size_t num_readers = 2;
    constexpr std::size_t iterations = 2000;
    constexpr std::size_t max_reader_yields = 10000;

    hpx::shared_mutex mtx;
    std::uint64_t value_a = 0;
    std::uint64_t value_b = 0;
    std::atomic<bool> done{false};
    std::atomic<std::uint64_t> shared_acquisitions{0};
    std::atomic<std::uint64_t> upgrade_acquisitions{0};
    std::atomic<std::uint64_t> shared_to_exclusive_acquisitions{0};

    std::vector<hpx::thread> writers;
    writers.reserve(num_writers);
    for (std::size_t w = 0; w != num_writers; ++w)
    {
        writers.emplace_back([&]() {
            for (std::size_t i = 0; i != iterations; ++i)
            {
                if (i % 2 == 0)
                {
                    while (!mtx.try_lock())
                    {
                        hpx::this_thread::yield();
                    }
                }
                else
                {
                    mtx.lock();
                }

                HPX_TEST_EQ(value_a, value_b);
                ++value_a;
                ++value_b;
                mtx.unlock();
            }
        });
    }

    std::vector<hpx::thread> readers;
    readers.reserve(num_readers);
    for (std::size_t r = 0; r != num_readers; ++r)
    {
        readers.emplace_back([&]() {
            std::uint64_t last_seen = 0;
            std::size_t step = 0;

            while (!done.load(std::memory_order_relaxed))
            {
                std::size_t const current_step = step++;
                if (current_step % 4 == 0)
                {
                    if (mtx.try_lock_upgrade())
                    {
                        upgrade_acquisitions.fetch_add(
                            1, std::memory_order_relaxed);
                        std::uint64_t const a = value_a;
                        std::uint64_t const b = value_b;
                        HPX_TEST_EQ(a, b);
                        HPX_TEST_LTE(last_seen, a);
                        last_seen = a;
                        mtx.unlock_upgrade();
                    }
                    hpx::this_thread::yield();
                    continue;
                }

                if (!mtx.try_lock_shared())
                {
                    hpx::this_thread::yield();
                    continue;
                }

                shared_acquisitions.fetch_add(1, std::memory_order_relaxed);
                std::uint64_t const a = value_a;
                std::uint64_t const b = value_b;
                HPX_TEST_EQ(a, b);
                HPX_TEST_LTE(last_seen, a);
                last_seen = a;

                if (current_step % 4 == 2 && mtx.try_unlock_shared_and_lock())
                {
                    shared_to_exclusive_acquisitions.fetch_add(
                        1, std::memory_order_relaxed);
                    HPX_TEST_EQ(value_a, value_b);
                    ++value_a;
                    ++value_b;
                    last_seen = value_a;
                    mtx.unlock();
                }
                else
                {
                    mtx.unlock_shared();
                }
                hpx::this_thread::yield();
            }
        });
    }

    for (auto& t : writers)
    {
        t.join();
    }

    for (std::size_t i = 0; i != max_reader_yields; ++i)
    {
        if (shared_acquisitions.load(std::memory_order_relaxed) != 0 &&
            upgrade_acquisitions.load(std::memory_order_relaxed) != 0 &&
            shared_to_exclusive_acquisitions.load(std::memory_order_relaxed) !=
                0)
        {
            break;
        }
        hpx::this_thread::yield();
    }

    done.store(true, std::memory_order_relaxed);
    for (auto& t : readers)
    {
        t.join();
    }

    HPX_TEST_LT(
        std::uint64_t{0}, shared_acquisitions.load(std::memory_order_relaxed));
    HPX_TEST_LT(
        std::uint64_t{0}, upgrade_acquisitions.load(std::memory_order_relaxed));
    HPX_TEST_LT(std::uint64_t{0},
        shared_to_exclusive_acquisitions.load(std::memory_order_relaxed));

    std::uint64_t const expected =
        static_cast<std::uint64_t>(num_writers * iterations) +
        shared_to_exclusive_acquisitions.load(std::memory_order_relaxed);
    HPX_TEST_EQ(value_a, expected);
    HPX_TEST_EQ(value_b, expected);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    test_multiple_readers();
    test_only_one_writer_permitted();
    test_reader_blocks_writer();
    test_unlocking_writer_unblocks_all_readers();
    test_unlocking_last_reader_only_unblocks_one_writer();
    test_contention_visibility();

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
