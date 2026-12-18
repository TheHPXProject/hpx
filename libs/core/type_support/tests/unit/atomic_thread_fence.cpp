//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::atomic_thread_fence orders accesses to normal memory, as
// std::atomic_thread_fence does. Device memory can't be tested here.

#include <hpx/modules/testing.hpp>
#include <hpx/modules/type_support.hpp>

#include <atomic>
#include <cstddef>
#include <thread>

constexpr std::size_t iterations = 10000;

// One thread passes values to the other, only the fences order the accesses
void test_message_passing(
    std::memory_order const release, std::memory_order const acquire)
{
    std::size_t data = 0;
    std::atomic<std::size_t> sent(0);
    std::atomic<std::size_t> received(0);

    std::thread sender([&]() {
        for (std::size_t i = 1; i <= iterations; ++i)
        {
            data = i;
            hpx::atomic_thread_fence(release);
            sent.store(i, std::memory_order_relaxed);

            while (received.load(std::memory_order_relaxed) != i)
                std::this_thread::yield();
            hpx::atomic_thread_fence(acquire);
        }
    });

    std::size_t wrong = 0;
    for (std::size_t i = 1; i <= iterations; ++i)
    {
        while (sent.load(std::memory_order_relaxed) != i)
            std::this_thread::yield();
        hpx::atomic_thread_fence(acquire);

        if (data != i)
            ++wrong;
        hpx::atomic_thread_fence(release);
        received.store(i, std::memory_order_relaxed);
    }
    sender.join();

    HPX_TEST_EQ(wrong, static_cast<std::size_t>(0));
}

// With sequentially consistent fences, at least one of two threads sees what
// the other one has written
void test_store_load()
{
    std::atomic<std::size_t> x(0);
    std::atomic<std::size_t> y(0);
    std::atomic<std::size_t> round(0);
    std::atomic<std::size_t> done(0);
    std::size_t seen_by_other = 0;

    std::thread other([&]() {
        for (std::size_t i = 1; i <= iterations; ++i)
        {
            while (round.load(std::memory_order_acquire) != i)
                std::this_thread::yield();
            y.store(i, std::memory_order_relaxed);
            hpx::atomic_thread_fence(std::memory_order_seq_cst);
            seen_by_other = x.load(std::memory_order_relaxed);
            done.store(i, std::memory_order_release);
        }
    });

    std::size_t wrong = 0;
    for (std::size_t i = 1; i <= iterations; ++i)
    {
        round.store(i, std::memory_order_release);
        x.store(i, std::memory_order_relaxed);
        hpx::atomic_thread_fence(std::memory_order_seq_cst);
        std::size_t const seen = y.load(std::memory_order_relaxed);

        while (done.load(std::memory_order_acquire) != i)
            std::this_thread::yield();
        if (seen != i && seen_by_other != i)
            ++wrong;
    }
    other.join();

    HPX_TEST_EQ(wrong, static_cast<std::size_t>(0));
}

int main()
{
    test_message_passing(std::memory_order_release, std::memory_order_acquire);
    test_message_passing(std::memory_order_acq_rel, std::memory_order_acq_rel);
    test_message_passing(std::memory_order_seq_cst, std::memory_order_seq_cst);
    test_store_load();

    return hpx::util::report_errors();
}
