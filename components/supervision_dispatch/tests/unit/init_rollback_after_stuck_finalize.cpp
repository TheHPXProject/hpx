//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An init() that fails ends the epoch it opened with event::failed. That
// event must reach the observers of the locality after the events published
// before it, also when those are still being delivered in the background:
//
//   1. the locality leaves (finalize()): event::completed of epoch E is
//      published in the background, and an observer is stuck with it;
//   2. init() opens epoch E + 1: its synchronous event::started is delivered
//      to that observer behind event::completed of E, in the background as
//      well;
//   3. init() fails (the init hook throws) and rolls back: event::failed of
//      E + 1.
//
// Every observer has to get completed (E), started (E + 1) and failed (E + 1),
// in this order, the stuck one once it has returned. Published synchronously,
// failed overtook started (E + 1), and the observer dropped that as outdated,
// as it arrived after the end of its epoch.
//
// A single locality: the observers live on it, they observe its own state.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/supervision_dispatch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

using hpx::supervision::event;
using hpx::supervision::lifecycle_event_notification;

namespace {

    constexpr std::chrono::milliseconds discovery_timeout{500};

    // generous, for loaded CI machines
    constexpr std::chrono::seconds test_timeout{10};

    // Waits until pred() returns true, or until timeout passed. Returns
    // pred().
    template <typename Pred>
    bool wait_until(Pred&& pred,
        std::chrono::steady_clock::duration const timeout = test_timeout)
    {
        auto const deadline = std::chrono::steady_clock::now() + timeout;
        while (!pred())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return pred();
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    // The events an observer got, with their epochs, in the order it got
    // them.
    struct event_recorder
    {
        mutable hpx::spinlock mtx;
        std::vector<std::pair<event, std::uint64_t>> events;

        void record(lifecycle_event_notification const& n)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            events.emplace_back(n.event, n.epoch);
        }

        // The position of the first (ev, epoch), or events.size().
        std::size_t find(event const ev, std::uint64_t const epoch) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return static_cast<std::size_t>(
                std::ranges::find(events, std::make_pair(ev, epoch)) -
                events.begin());
        }

        bool got(event const ev, std::uint64_t const epoch) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return std::ranges::find(events, std::make_pair(ev, epoch)) !=
                events.end();
        }
    };

    // The callback of the stuck observer doesn't return for completed of
    // stuck_epoch before it is released.
    std::atomic<std::uint64_t> stuck_epoch{0};
    std::atomic<bool> stuck{false};
    std::atomic<bool> released{false};
}    // namespace

void test_rollback_after_stuck_finalize()
{
    hpx::id_type const here = hpx::find_here();

    hpx::supervision::registry local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    std::uint64_t const epoch = hpx::supervision::query_state(here).epoch;
    stuck_epoch.store(epoch, std::memory_order_release);

    // Both observers record what they get.
    auto const stuck_recorder = std::make_shared<event_recorder>();
    hpx::id_type const stuck_handle = hpx::supervision::register_observer(
        here, [stuck_recorder](lifecycle_event_notification const& n) {
            stuck_recorder->record(n);
            if (n.event == event::completed &&
                n.epoch == stuck_epoch.load(std::memory_order_acquire))
            {
                stuck.store(true, std::memory_order_release);
                wait_until(
                    [] { return released.load(std::memory_order_acquire); },
                    std::chrono::seconds(120));
            }
            return true;
        });
    auto const recorder = std::make_shared<event_recorder>();
    hpx::id_type const recorder_handle = hpx::supervision::register_observer(
        here, [recorder](lifecycle_event_notification const& n) {
            recorder->record(n);
            return true;
        });

    // 1. leave; the observers are told in the background, the stuck one
    // holds completed (E)
    hpx::supervision::finalize();
    local_registry = hpx::supervision::registry();
    HPX_TEST(wait_until([] { return stuck.load(std::memory_order_acquire); }));

    // 2. and 3.: an init() that opens E + 1 and fails
    hpx::supervision::testing::set_init_hook_for_testing(
        [] { throw std::runtime_error("init fails for the test"); });
    bool init_failed = false;
    try
    {
        local_registry =
            hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    }
    catch (std::runtime_error const&)
    {
        init_failed = true;
    }
    hpx::supervision::testing::set_init_hook_for_testing({});
    HPX_TEST(init_failed);

    // An observer gets the end of E, then the start and the end of E + 1.
    auto const check_order = [&](event_recorder const& r) {
        HPX_TEST(wait_until([&] {
            return r.got(event::completed, epoch) &&
                r.got(event::started, epoch + 1) &&
                r.got(event::failed, epoch + 1);
        }));
        HPX_TEST_LT(
            r.find(event::completed, epoch), r.find(event::started, epoch + 1));
        HPX_TEST_LT(r.find(event::started, epoch + 1),
            r.find(event::failed, epoch + 1));
    };

    // the recording one doesn't wait for the stuck one
    check_order(*recorder);

    released.store(true, std::memory_order_release);
    check_order(*stuck_recorder);

    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::supervision::unregister_observer(stuck_handle, ec);
    hpx::supervision::unregister_observer(recorder_handle, ec);
}

int hpx_main()
{
    test_rollback_after_stuck_finalize();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
