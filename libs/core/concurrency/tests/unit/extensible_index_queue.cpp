//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/barrier.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/optional.hpp>
#include <hpx/program_options.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <random>
#include <vector>

using queue_type = hpx::concurrency::detail::extensible_index_queue<>;
using hpx::concurrency::detail::queue_end;

unsigned int seed = std::random_device{}();

void test_basic()
{
    {
        // A default constructed queue is empty and has no room.
        queue_type q;

        HPX_TEST(q.empty());
        HPX_TEST_EQ(q.capacity(), std::uint32_t(0));
        HPX_TEST(!q.pop_left());
        HPX_TEST(!q.pop_right());
    }

    std::vector<std::uint32_t> buffer(16);

    {
        // Popping from the right gives the item pushed last first.
        queue_type q(buffer.data(), 16);
        HPX_TEST(q.empty());
        HPX_TEST_EQ(q.capacity(), std::uint32_t(16));

        for (std::uint32_t i = 0; i != 5; ++i)
        {
            q.push_right(100 + i);
        }
        HPX_TEST(!q.empty());

        for (std::uint32_t i = 5; i != 0; --i)
        {
            hpx::optional<std::uint32_t> item = q.pop_right();
            HPX_TEST(item);
            HPX_TEST_EQ(*item, 100 + i - 1);
        }
        HPX_TEST(q.empty());
        HPX_TEST(!q.pop_left());
        HPX_TEST(!q.pop_right());
    }

    {
        // Popping from the left gives the oldest item first.
        queue_type q(buffer.data(), 16);
        for (std::uint32_t i = 0; i != 5; ++i)
        {
            q.push_right(200 + i);
        }

        for (std::uint32_t i = 0; i != 5; ++i)
        {
            hpx::optional<std::uint32_t> item = q.pop_left();
            HPX_TEST(item);
            HPX_TEST_EQ(*item, 200 + i);
        }
        HPX_TEST(q.empty());
        HPX_TEST(!q.pop_left());
        HPX_TEST(!q.pop_right());
    }

    {
        // Pushes and pops from both ends together: the owner reuses the
        // positions it popped from the right, never the ones taken from the
        // left.
        queue_type q(buffer.data(), 16);
        q.push_right(1);
        q.push_right(2);
        q.push_right(3);
        HPX_TEST_EQ(*q.pop<queue_end::left>(), std::uint32_t(1));
        HPX_TEST_EQ(*q.pop<queue_end::right>(), std::uint32_t(3));
        q.push_right(4);
        q.push_right(5);
        HPX_TEST_EQ(*q.pop_left(), std::uint32_t(2));
        HPX_TEST_EQ(*q.pop_left(), std::uint32_t(4));
        HPX_TEST_EQ(*q.pop_right(), std::uint32_t(5));
        HPX_TEST(q.empty());

        // the queue can still be pushed to up to its capacity in total
        for (std::uint32_t i = 0; i != 16 - 4; ++i)
        {
            q.push_right(i);
        }
        HPX_TEST(!q.empty());

        // A reset empties the queue, and it starts over at position zero.
        q.reset(buffer.data(), 16);
        HPX_TEST(q.empty());
        for (std::uint32_t i = 0; i != 16; ++i)
        {
            q.push_right(300 + i);
        }
        for (std::uint32_t i = 0; i != 16; ++i)
        {
            HPX_TEST_EQ(*q.pop_left(), 300 + i);
        }
        HPX_TEST(q.empty());
    }

    {
        // A copy shares the buffer but not the positions.
        queue_type q(buffer.data(), 16);
        q.push_right(7);
        q.push_right(8);

        queue_type copy(q);
        HPX_TEST_EQ(*copy.pop_left(), std::uint32_t(7));
        HPX_TEST_EQ(*q.pop_left(), std::uint32_t(7));
        HPX_TEST_EQ(*q.pop_right(), std::uint32_t(8));
        HPX_TEST(q.empty());
        HPX_TEST(!copy.empty());
    }

    {
        // Items wider than 32 bits: the positions stay 32 bit.
        std::vector<std::uint64_t> wide(4);
        hpx::concurrency::detail::extensible_index_queue<std::uint64_t> q(
            wide.data(), 4);
        q.push_right(0x1234'5678'9abc'def0);
        q.push_right(0xffff'ffff'0000'0001);
        HPX_TEST_EQ(*q.pop_left(), std::uint64_t(0x1234'5678'9abc'def0));
        HPX_TEST_EQ(*q.pop_right(), std::uint64_t(0xffff'ffff'0000'0001));
        HPX_TEST(q.empty());
    }
}

///////////////////////////////////////////////////////////////////////////////
// One owner pushes bursts of items and pops some of them from the right, the
// other threads steal from the left at the same time. Every item comes out
// once.
void test_concurrent_owner_and_thieves()
{
    std::uint32_t const items = 200000;
    std::size_t const num_threads = hpx::get_num_worker_threads();
    HPX_TEST_LTE(std::size_t(2), num_threads);

    std::vector<std::uint32_t> buffer(items);
    queue_type q(buffer.data(), items);

    std::atomic<bool> owner_done{false};
    std::vector<std::vector<std::uint32_t>> popped(num_threads);
    auto b = std::make_shared<hpx::barrier<>>(num_threads);

    auto owner = [&]() {
        std::mt19937 r(seed);
        std::uniform_int_distribution<std::uint32_t> burst(1, 8);
        std::uniform_int_distribution<std::uint32_t> pops(0, 3);

        b->arrive_and_wait();

        std::uint32_t next = 0;
        while (next != items)
        {
            for (std::uint32_t n = burst(r); n != 0 && next != items; --n)
            {
                q.push_right(next++);
            }
            for (std::uint32_t n = pops(r); n != 0; --n)
            {
                if (auto item = q.pop_right())
                {
                    popped[0].push_back(*item);
                }
            }
        }
        while (auto item = q.pop_right())
        {
            popped[0].push_back(*item);
        }
        owner_done.store(true, std::memory_order_release);
    };

    auto thief = [&](std::size_t i) {
        b->arrive_and_wait();
        while (true)
        {
            bool const done = owner_done.load(std::memory_order_acquire);
            if (auto item = q.pop_left())
            {
                popped[i].push_back(*item);
            }
            else if (done)
            {
                break;
            }
            else
            {
                hpx::this_thread::yield();
            }
        }
    };

    std::vector<hpx::future<void>> fs;
    fs.push_back(hpx::async(owner));
    for (std::size_t i = 1; i != num_threads; ++i)
    {
        fs.push_back(hpx::async(thief, i));
    }
    hpx::wait_all(fs);

    HPX_TEST(q.empty());

    std::vector<std::uint32_t> all;
    for (auto const& p : popped)
    {
        all.insert(all.end(), p.begin(), p.end());
    }
    HPX_TEST_EQ(all.size(), std::size_t(items));
    std::sort(all.begin(), all.end());
    for (std::uint32_t i = 0; i != all.size(); ++i)
    {
        HPX_TEST_EQ(all[i], i);
    }
}

///////////////////////////////////////////////////////////////////////////////
// The pattern of the dependent jobs: each thread owns a queue (one segment of
// a shared buffer). It runs jobs from its own queue (the newest first), or
// steals from the other queues (the oldest first). A job that finishes counts
// down its successors and pushes the ones it makes ready onto the queue of
// the thread that ran it. Each job runs once, after all its predecessors.
void test_dependent_graph()
{
    std::uint32_t const jobs = 20000;
    std::size_t const num_threads = hpx::get_num_worker_threads();

    // a random graph without cycles: a job depends on up to three earlier
    // ones
    std::mt19937 r(seed + 1);
    std::vector<std::vector<std::uint32_t>> successors(jobs);
    std::vector<std::uint32_t> predecessor_count(jobs, 0);
    std::vector<std::vector<std::uint32_t>> predecessors(jobs);
    for (std::uint32_t j = 1; j != jobs; ++j)
    {
        std::uniform_int_distribution<std::uint32_t> earlier(
            j > 64 ? j - 64 : 0, j - 1);
        std::uniform_int_distribution<int> count(0, 3);
        for (int n = count(r); n != 0; --n)
        {
            std::uint32_t const p = earlier(r);
            if (std::find(predecessors[j].begin(), predecessors[j].end(), p) ==
                predecessors[j].end())
            {
                predecessors[j].push_back(p);
                successors[p].push_back(j);
                ++predecessor_count[j];
            }
        }
    }

    std::unique_ptr<std::atomic<std::uint32_t>[]> waiting(
        new std::atomic<std::uint32_t>[jobs]);
    std::unique_ptr<std::atomic<int>[]> runs(new std::atomic<int>[jobs]);
    std::unique_ptr<std::atomic<bool>[]> finished(new std::atomic<bool>[jobs]);
    for (std::uint32_t j = 0; j != jobs; ++j)
    {
        waiting[j].store(predecessor_count[j], std::memory_order_relaxed);
        runs[j].store(0, std::memory_order_relaxed);
        finished[j].store(false, std::memory_order_relaxed);
    }

    // one block of num_threads segments, each with room for all jobs
    std::vector<std::uint32_t> buffer(num_threads * jobs);
    std::vector<queue_type> queues(num_threads);
    for (std::size_t t = 0; t != num_threads; ++t)
    {
        queues[t].reset(buffer.data() + t * jobs, jobs);
    }

    // the jobs that wait for nothing go to the queues in turn
    std::size_t next_queue = 0;
    for (std::uint32_t j = 0; j != jobs; ++j)
    {
        if (predecessor_count[j] == 0)
        {
            queues[next_queue].push_right(j);
            next_queue = (next_queue + 1) % num_threads;
        }
    }

    std::atomic<std::uint32_t> jobs_done{0};
    std::atomic<bool> order_broken{false};
    auto b = std::make_shared<hpx::barrier<>>(num_threads);

    auto worker = [&](std::size_t t) {
        b->arrive_and_wait();

        auto run = [&](std::uint32_t j) {
            // all predecessors have finished
            for (std::uint32_t const p : predecessors[j])
            {
                if (!finished[p].load(std::memory_order_acquire))
                {
                    order_broken = true;
                }
            }
            ++runs[j];
            finished[j].store(true, std::memory_order_release);

            for (std::uint32_t const s : successors[j])
            {
                if (waiting[s].fetch_sub(1, std::memory_order_acq_rel) == 1)
                {
                    queues[t].push_right(s);
                }
            }
            ++jobs_done;
        };

        while (jobs_done.load(std::memory_order_acquire) != jobs)
        {
            if (auto j = queues[t].pop_right())
            {
                run(*j);
                continue;
            }

            bool stolen = false;
            for (std::size_t offset = 1; offset != num_threads; ++offset)
            {
                if (auto j = queues[(t + offset) % num_threads].pop_left())
                {
                    run(*j);
                    stolen = true;
                    break;
                }
            }
            if (!stolen)
            {
                hpx::this_thread::yield();
            }
        }
    };

    std::vector<hpx::future<void>> fs;
    for (std::size_t t = 0; t != num_threads; ++t)
    {
        fs.push_back(hpx::async(worker, t));
    }
    hpx::wait_all(fs);

    HPX_TEST(!order_broken);
    HPX_TEST_EQ(jobs_done.load(), jobs);
    for (std::uint32_t j = 0; j != jobs; ++j)
    {
        HPX_TEST_EQ(runs[j].load(), 1);
    }
    for (auto const& q : queues)
    {
        HPX_TEST(q.empty());
    }
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
    {
        seed = vm["seed"].as<unsigned int>();
    }
    std::cout << "Using seed: " << seed << '\n';

    test_basic();
    for (int i = 0; i != 10; ++i)
    {
        test_concurrent_owner_and_thieves();
        test_dependent_graph();
        ++seed;
    }

    return hpx::local::finalize();
}

int main(int argc, char** argv)
{
    hpx::local::init_params i;
    hpx::program_options::options_description desc_cmdline(
        "usage: " HPX_APPLICATION_STRING " [options]");
    desc_cmdline.add_options()("seed,s",
        hpx::program_options::value<unsigned int>(),
        "the random number generator seed to use for this run");
    i.desc_cmdline = desc_cmdline;
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, i), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
