//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The choice of the workers that may poll the network and the polling role of
// polling_workers::load (scheduler_base::may_poll_network), without a runtime:
// which workers may poll by choice and phase, that up to k idle workers hold
// the role until they release it, that a holder counts its polls, and that
// more than k workers never hold it at once.

#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <ranges>
#include <thread>
#include <vector>

namespace policies = hpx::threads::policies;
using policies::background_phase;
using policies::polling_workers;
using policies::detail::polling_role;
using policies::detail::polling_worker_state;

namespace {

    // the states of the given number of workers, all idle
    std::vector<polling_worker_state> idle_workers(std::size_t const count)
    {
        return std::vector<polling_worker_state>(count);
    }

    void set_busy(polling_worker_state& state)
    {
        state.phase.store(background_phase::busy, std::memory_order_relaxed);
    }

    void test_all()
    {
        polling_role role;
        auto workers = idle_workers(8);
        HPX_TEST(role.choice() == polling_workers::all);
        for (std::size_t worker : {0, 1, 7})
        {
            HPX_TEST(role.may_poll(worker, workers[worker]));
            set_busy(workers[worker]);
            HPX_TEST(role.may_poll(worker, workers[worker]));
        }
        HPX_TEST_EQ(role.holder_count(), std::size_t(0));
    }

    void test_fixed()
    {
        polling_role role;
        auto workers = idle_workers(4);
        role.set(polling_workers::fixed, 2);
        set_busy(workers[1]);
        HPX_TEST(role.may_poll(0, workers[0]));
        HPX_TEST(role.may_poll(1, workers[1]));
        HPX_TEST(!role.may_poll(2, workers[2]));
        set_busy(workers[3]);
        HPX_TEST(!role.may_poll(3, workers[3]));
        HPX_TEST_EQ(role.holder_count(), std::size_t(0));
    }

    void test_load()
    {
        polling_role role;
        auto workers = idle_workers(4);
        role.set(polling_workers::load);
        HPX_TEST_EQ(role.count(), std::size_t(1));

        // an idle worker takes the free role and keeps it; each answer that
        // lets it poll is one poll
        HPX_TEST(role.may_poll(1, workers[1]));
        HPX_TEST(workers[1].holds.load());
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));
        HPX_TEST(role.may_poll(1, workers[1]));
        HPX_TEST_EQ(workers[1].polls.load(), std::uint32_t(2));

        // nobody else polls while it holds the role, idle or busy
        HPX_TEST(!role.may_poll(2, workers[2]));
        set_busy(workers[3]);
        HPX_TEST(!role.may_poll(3, workers[3]));

        // only the holder releases it
        role.release(workers[2]);
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));
        role.release(workers[1]);
        HPX_TEST(!workers[1].holds.load());
        HPX_TEST_EQ(role.holder_count(), std::size_t(0));

        // a busy worker polls while the role is free, without taking it
        HPX_TEST(role.may_poll(3, workers[3]));
        HPX_TEST_EQ(role.holder_count(), std::size_t(0));

        // the next idle worker takes it
        HPX_TEST(role.may_poll(2, workers[2]));
        HPX_TEST(workers[2].holds.load());
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));

        // another choice keeps the holder until it releases the role
        role.set(polling_workers::all);
        HPX_TEST(role.may_poll(1, workers[1]));
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));
        role.release(workers[2]);
        HPX_TEST_EQ(role.holder_count(), std::size_t(0));
    }

    void test_load_k()
    {
        polling_role role;
        auto workers = idle_workers(5);
        role.set(polling_workers::load, 2);

        // two idle workers take the role, a third one doesn't get it
        HPX_TEST(role.may_poll(1, workers[1]));
        HPX_TEST(role.may_poll(2, workers[2]));
        HPX_TEST_EQ(role.holder_count(), std::size_t(2));
        HPX_TEST(role.may_poll(1, workers[1]));
        HPX_TEST_EQ(role.holder_count(), std::size_t(2));
        HPX_TEST(!role.may_poll(3, workers[3]));

        // a busy worker polls only while fewer than k hold it
        set_busy(workers[4]);
        HPX_TEST(!role.may_poll(4, workers[4]));
        role.release(workers[1]);
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));
        HPX_TEST(role.may_poll(4, workers[4]));
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));

        // the next idle worker takes the free place
        HPX_TEST(role.may_poll(3, workers[3]));
        HPX_TEST_EQ(role.holder_count(), std::size_t(2));
        HPX_TEST(!role.may_poll(4, workers[4]));

        // fewer places: the holders keep the role, nobody takes it until
        // fewer than the new count hold it
        role.set(polling_workers::load, 1);
        HPX_TEST(role.may_poll(2, workers[2]));
        HPX_TEST(!role.may_poll(1, workers[1]));
        role.release(workers[2]);
        HPX_TEST(!role.may_poll(1, workers[1]));
        role.release(workers[3]);
        HPX_TEST(role.may_poll(1, workers[1]));
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));
    }

    // A refused idle worker spins its rounds and is still refused: the
    // rounds change nothing about who holds the role.
    void test_refused_rounds()
    {
        polling_role role;
        auto workers = idle_workers(3);
        role.set(polling_workers::load, 1);
        HPX_TEST_EQ(role.refused_rounds(), std::uint32_t(0));
        role.set_refused_rounds(4);
        HPX_TEST_EQ(role.refused_rounds(), std::uint32_t(4));

        HPX_TEST(role.may_poll(0, workers[0]));
        HPX_TEST(!role.may_poll(1, workers[1]));
        HPX_TEST(!workers[1].holds.load());
        HPX_TEST_EQ(workers[1].polls.load(), std::uint32_t(0));
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));

        // a busy worker is refused without the rounds, as before
        set_busy(workers[2]);
        HPX_TEST(!role.may_poll(2, workers[2]));

        // the next idle worker takes the role once it is free
        role.release(workers[0]);
        HPX_TEST(role.may_poll(1, workers[1]));
        HPX_TEST(workers[1].holds.load());

        role.set_refused_rounds(0);
        HPX_TEST_EQ(role.refused_rounds(), std::uint32_t(0));
        HPX_TEST(!role.may_poll(0, workers[0]));
    }

    // Idle workers ask for the role and release it right away, as holders
    // that start a busy step do: never more than k hold it at once, and
    // every successful ask is one poll of the worker that asked.
    void test_load_concurrent(std::size_t const k)
    {
        constexpr std::size_t num_workers = 6;
        constexpr std::size_t rounds = 100000;

        polling_role role;
        role.set(polling_workers::load, k);
        auto workers = idle_workers(num_workers);

        std::atomic<std::size_t> polling{0};
        std::atomic<bool> too_many{false};
        std::atomic<std::size_t> polls{0};

        auto const poll_rounds = [&](std::size_t const worker) {
            std::ranges::for_each(
                std::views::iota(std::size_t(0), rounds), [&](std::size_t) {
                    if (role.may_poll(worker, workers[worker]))
                    {
                        if (polling.fetch_add(1) >= k)
                        {
                            too_many = true;
                        }
                        polling.fetch_sub(1);
                        ++polls;
                        role.release(workers[worker]);
                    }
                });
        };

        std::vector<std::thread> threads;
        threads.reserve(num_workers);
        std::ranges::for_each(std::views::iota(std::size_t(0), num_workers),
            [&](std::size_t const worker) {
                threads.emplace_back(poll_rounds, worker);
            });
        std::ranges::for_each(threads, [](std::thread& t) { t.join(); });

        HPX_TEST(!too_many.load());
        HPX_TEST_LT(std::size_t(0), polls.load());
        HPX_TEST_EQ(role.holder_count(), std::size_t(0));
        HPX_TEST_EQ(
            std::accumulate(workers.begin(), workers.end(), std::size_t(0),
                [](std::size_t const sum, polling_worker_state const& state) {
                    return sum + state.polls.load();
                }),
            polls.load());
    }
}    // namespace

int main()
{
    test_all();
    test_fixed();
    test_load();
    test_load_k();
    test_refused_rounds();
    test_load_concurrent(1);
    test_load_concurrent(3);

    return hpx::util::report_errors();
}
