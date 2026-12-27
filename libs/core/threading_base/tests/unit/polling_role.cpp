//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The choice of the workers that may poll the network and the polling role of
// polling_workers::load (scheduler_base::may_poll_network), without a runtime:
// which workers may poll by choice and phase, that one idle worker (or up to
// k of them) holds the role until it releases it, and that more than k
// workers never hold it at once.

#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <ranges>
#include <thread>
#include <vector>

namespace policies = hpx::threads::policies;
using policies::background_phase;
using policies::polling_workers;
using policies::detail::polling_role;

namespace {

    constexpr std::size_t no_holder = static_cast<std::size_t>(-1);

    void test_all()
    {
        polling_role role;
        HPX_TEST(role.choice() == polling_workers::all);
        for (std::size_t worker : {0, 1, 7})
        {
            HPX_TEST(role.may_poll(worker, background_phase::idle));
            HPX_TEST(role.may_poll(worker, background_phase::busy));
        }
        HPX_TEST_EQ(role.holder(), no_holder);
    }

    void test_fixed()
    {
        polling_role role;
        role.set(polling_workers::fixed, 2);
        HPX_TEST(role.may_poll(0, background_phase::idle));
        HPX_TEST(role.may_poll(1, background_phase::busy));
        HPX_TEST(!role.may_poll(2, background_phase::idle));
        HPX_TEST(!role.may_poll(2, background_phase::busy));
        HPX_TEST_EQ(role.holder(), no_holder);
    }

    void test_load()
    {
        polling_role role;
        role.set(polling_workers::load);

        // an idle worker takes the free role and keeps it
        HPX_TEST(role.may_poll(1, background_phase::idle));
        HPX_TEST_EQ(role.holder(), std::size_t(1));
        HPX_TEST(role.may_poll(1, background_phase::idle));

        // nobody else polls while it holds the role, idle or busy
        HPX_TEST(!role.may_poll(2, background_phase::idle));
        HPX_TEST(!role.may_poll(3, background_phase::busy));

        // only the holder releases it
        role.release(2);
        HPX_TEST_EQ(role.holder(), std::size_t(1));
        role.release(1);
        HPX_TEST_EQ(role.holder(), no_holder);

        // a busy worker polls while the role is free, without taking it
        HPX_TEST(role.may_poll(3, background_phase::busy));
        HPX_TEST_EQ(role.holder(), no_holder);

        // the next idle worker takes it
        HPX_TEST(role.may_poll(2, background_phase::idle));
        HPX_TEST_EQ(role.holder(), std::size_t(2));

        // another choice frees the role
        role.set(polling_workers::all);
        HPX_TEST_EQ(role.holder(), no_holder);
        HPX_TEST(role.may_poll(1, background_phase::idle));
    }

    void test_load_k()
    {
        polling_role role;
        role.set(polling_workers::load, 2);

        // two idle workers take a slot each, a third one doesn't get one
        HPX_TEST(role.may_poll(1, background_phase::idle));
        HPX_TEST(role.may_poll(2, background_phase::idle));
        HPX_TEST_EQ(role.holder_count(), std::size_t(2));
        HPX_TEST(role.may_poll(1, background_phase::idle));
        HPX_TEST_EQ(role.holder_count(), std::size_t(2));
        HPX_TEST(!role.may_poll(3, background_phase::idle));

        // a busy worker polls only while a slot is free
        HPX_TEST(!role.may_poll(4, background_phase::busy));
        role.release(1);
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));
        HPX_TEST(role.may_poll(4, background_phase::busy));
        HPX_TEST_EQ(role.holder_count(), std::size_t(1));

        // the next idle worker takes the free slot
        HPX_TEST(role.may_poll(3, background_phase::idle));
        HPX_TEST_EQ(role.holder_count(), std::size_t(2));
        HPX_TEST(!role.may_poll(4, background_phase::busy));

        // another choice frees every slot
        role.set(polling_workers::load, 2);
        HPX_TEST_EQ(role.holder_count(), std::size_t(0));
    }

    // the number of slots is 1 to max_polling_holders
    void test_load_slots_clamped()
    {
        using policies::detail::max_polling_holders;

        polling_role role;
        role.set(polling_workers::load, 0);
        HPX_TEST(role.may_poll(0, background_phase::idle));
        HPX_TEST(!role.may_poll(1, background_phase::idle));

        role.set(polling_workers::load, 1000);
        std::ranges::for_each(
            std::views::iota(std::size_t(0), max_polling_holders),
            [&](std::size_t const worker) {
                HPX_TEST(role.may_poll(worker, background_phase::idle));
            });
        HPX_TEST_EQ(role.holder_count(), max_polling_holders);
        HPX_TEST(!role.may_poll(max_polling_holders, background_phase::idle));
    }

    // Idle workers ask for the role and release it right away, as workers
    // that find work after a poll do: never more than k hold it at once.
    void test_load_concurrent(std::size_t const k)
    {
        constexpr std::size_t num_workers = 6;
        constexpr std::size_t rounds = 100000;

        polling_role role;
        role.set(polling_workers::load, k);

        std::atomic<std::size_t> polling{0};
        std::atomic<bool> too_many{false};
        std::atomic<std::size_t> polls{0};

        auto const poll_rounds = [&](std::size_t const worker) {
            std::ranges::for_each(
                std::views::iota(std::size_t(0), rounds), [&](std::size_t) {
                    if (role.may_poll(worker, background_phase::idle))
                    {
                        if (polling.fetch_add(1) >= k)
                        {
                            too_many = true;
                        }
                        polling.fetch_sub(1);
                        ++polls;
                        role.release(worker);
                    }
                });
        };

        std::vector<std::thread> workers;
        workers.reserve(num_workers);
        std::ranges::for_each(std::views::iota(std::size_t(0), num_workers),
            [&](std::size_t const worker) {
                workers.emplace_back(poll_rounds, worker);
            });
        std::ranges::for_each(workers, [](std::thread& t) { t.join(); });

        HPX_TEST(!too_many.load());
        HPX_TEST_LT(std::size_t(0), polls.load());
        HPX_TEST_EQ(role.holder_count(), std::size_t(0));
    }
}    // namespace

int main()
{
    test_all();
    test_fixed();
    test_load();
    test_load_k();
    test_load_slots_clamped();
    test_load_concurrent(1);
    test_load_concurrent(3);

    return hpx::util::report_errors();
}
