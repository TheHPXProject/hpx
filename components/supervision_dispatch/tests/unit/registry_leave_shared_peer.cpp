//  Copyright (c) 2026 Rohan Pattanayak
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Two registries on one locality that have joined the same peer share the state
// this locality keeps for it. One of them leaving the peer must not remove
// that state, nor the observers registered for it, while the other one still
// uses it. The last one that uses it removes it, also if its join has failed.
//
// The peer is this locality itself, so all of this happens on one locality.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <stdexcept>

using hpx::supervision::event;

namespace {

    hpx::supervision::lifecycle_state local_state(hpx::id_type const& peer)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        return hpx::supervision::query_state(peer, ec);
    }
}    // namespace

void test_leave_keeps_shared_state()
{
    hpx::id_type const here = hpx::find_here();

    hpx::supervision::registry const first(here);
    hpx::supervision::registry const second(here);

    hpx::supervision::joined_peer const first_join =
        first.join(hpx::launch::sync, here);
    hpx::supervision::joined_peer const second_join =
        second.join(hpx::launch::sync, here);

    std::uint64_t const epoch = local_state(here).epoch;
    hpx::supervision::publish_event(here, event::running, epoch);

    auto const suspended = std::make_shared<std::atomic<bool>>(false);
    hpx::supervision::register_observer(here,
        [suspended](hpx::supervision::lifecycle_event_notification const& n) {
            if (n.event == event::suspending)
            {
                suspended->store(true, std::memory_order_release);
            }
            return true;
        });

    // The first registry leaves, the second one still uses the state.
    first.leave(here, first_join).get();
    HPX_TEST(first.snapshot_peers(hpx::launch::sync).empty());
    HPX_TEST_EQ(second.snapshot_peers(hpx::launch::sync).size(),
        static_cast<std::size_t>(1));
    HPX_TEST(local_state(here).last_event == event::running);
    HPX_TEST_EQ(local_state(here).epoch, epoch);

    // The observer is still registered. (This waits for the observers.)
    hpx::supervision::publish_event(here, event::suspending, epoch);
    HPX_TEST(suspended->load(std::memory_order_acquire));

    // The last one that leaves removes the state.
    second.leave(here, second_join).get();
    HPX_TEST(second.snapshot_peers(hpx::launch::sync).empty());
    HPX_TEST(local_state(here).last_event == event::unknown);
}

// The first registry leaves while the second one is joining the peer, so it
// keeps the state for that join. The join fails then, and has to remove it.
void test_failed_join_removes_shared_state()
{
    hpx::id_type const here = hpx::find_here();

    hpx::supervision::registry const first(here);
    hpx::supervision::registry const second(here);

    hpx::supervision::joined_peer const first_join =
        first.join(hpx::launch::sync, here);
    hpx::supervision::publish_event(
        here, event::running, local_state(here).epoch);

    bool kept = false;
    hpx::supervision::testing::set_join_hook_for_testing([&] {
        first.leave(here, first_join).get();
        kept = local_state(here).last_event == event::running;
        throw std::runtime_error("the join fails for the test");
    });

    bool join_failed = false;
    try
    {
        second.join(hpx::launch::sync, here);
    }
    catch (std::exception const&)
    {
        join_failed = true;
    }
    hpx::supervision::testing::set_join_hook_for_testing({});

    HPX_TEST(join_failed);
    HPX_TEST(kept);
    HPX_TEST(first.snapshot_peers(hpx::launch::sync).empty());
    HPX_TEST(second.snapshot_peers(hpx::launch::sync).empty());
    HPX_TEST(local_state(here).last_event == event::unknown);
}

int hpx_main()
{
    test_leave_keeps_shared_state();
    test_failed_join_removes_shared_state();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
