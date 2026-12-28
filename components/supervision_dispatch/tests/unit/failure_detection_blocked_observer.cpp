//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An observer of the state mirrored for a peer waits, in its callback for a
// heartbeat, for a call to that peer, which falls silent and never answers.
// Fencing the peer has to abandon that call: it must not wait for the observer
// first, only the abandoned call lets the callback return.
//
// Locality 0 drives the test and supervises locality 1, whose heartbeat is
// stopped to make it silent. The failure-detection timeout is set in
// CMakeLists.txt.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <vector>

using hpx::supervision::event;

namespace {

    // short: the other locality may not have registered its registry yet,
    // discovery waits for it until this ran out
    constexpr std::chrono::milliseconds discovery_timeout{500};

    // generous, for loaded CI machines
    constexpr std::chrono::seconds test_timeout{10};

    // the peer is fenced a few failure-detection timeouts after it fell silent
    constexpr std::chrono::seconds fence_timeout{30};

    // The peer answers the call after this time, so that the test ends if the
    // call isn't abandoned. Longer than fence_timeout.
    constexpr std::chrono::seconds answer_timeout{60};

    // the registry of locality 1, see init_here()
    hpx::supervision::registry& peer_registry()
    {
        static hpx::supervision::registry registry;
        return registry;
    }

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

    // Between the observer and the test (on locality 0). They publish no other
    // data, except call_failed, which is written before returned is released.
    std::atomic<bool> armed{false};
    std::atomic<bool> entered{false};
    std::atomic<bool> call_failed{false};
    std::atomic<bool> returned{false};

    // on locality 1: lets never_answer() return
    std::atomic<bool> answer{false};
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Actions run on locality 1

void init_here()
{
    peer_registry() =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
}
HPX_PLAIN_ACTION(init_here, init_here_action)

// Stops the heartbeat of this locality: it falls silent while it stays
// joined, as if it had crashed.
void suspend_heartbeat_here()
{
    hpx::supervision::testing::suspend_heartbeat_for_testing();
}
HPX_PLAIN_ACTION(suspend_heartbeat_here, suspend_heartbeat_here_action)

// Doesn't return before answer was set, or answer_timeout passed.
void never_answer()
{
    wait_until(
        [] { return answer.load(std::memory_order_relaxed); }, answer_timeout);
}
HPX_PLAIN_ACTION(never_answer, never_answer_action)

void finalize_here()
{
    answer.store(true, std::memory_order_relaxed);
    hpx::supervision::finalize();
    peer_registry() = hpx::supervision::registry();
}
HPX_PLAIN_ACTION(finalize_here, finalize_here_action)

///////////////////////////////////////////////////////////////////////////////
// The state this locality mirrors for peer.
hpx::supervision::lifecycle_state mirrored_state(hpx::id_type const& peer)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    return hpx::supervision::query_state(peer, ec);
}

void test_fence_releases_observer(hpx::id_type const& peer)
{
    // The peer starts first: this locality isn't registered yet, so the peer
    // doesn't join it.
    init_here_action()(peer);

    // This locality supervises the peer: its discovery pass joins it, the
    // explicit join makes sure (it returns the existing entry otherwise).
    hpx::supervision::registry const local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    hpx::supervision::joined_peer const joined =
        local_registry.join(hpx::launch::sync, peer);
    HPX_TEST_EQ(joined.target, peer);

    HPX_TEST(wait_until(
        [&] { return mirrored_state(peer).last_event == event::running; }));

    hpx::id_type const observer = hpx::supervision::register_observer(
        peer, [peer](hpx::supervision::lifecycle_event_notification const& n) {
            if (n.event == event::running &&
                armed.exchange(false, std::memory_order_relaxed))
            {
                entered.store(true, std::memory_order_relaxed);

                hpx::error_code ec(hpx::throwmode::lightweight);
                hpx::async<never_answer_action>(peer).get(ec);

                call_failed.store(
                    static_cast<bool>(ec), std::memory_order_relaxed);
                returned.store(true, std::memory_order_release);
            }
            return true;
        });

    // blocked in the callback for one of the peer's next heartbeats
    armed.store(true, std::memory_order_relaxed);
    HPX_TEST(
        wait_until([] { return entered.load(std::memory_order_relaxed); }));

    // the peer falls silent and is fenced, which ends the call
    suspend_heartbeat_here_action()(peer);
    HPX_TEST(wait_until([] { return returned.load(std::memory_order_acquire); },
        fence_timeout));
    HPX_TEST(call_failed.load(std::memory_order_relaxed));
    HPX_TEST(mirrored_state(peer).last_event == event::failed);

    hpx::supervision::unregister_observer(observer);

    // The fence records failed before it tells the parcel layer that the peer
    // is lost, which abandons the calls to the peer still in flight then: this
    // call may be one of them, if it starts in between. Its outcome doesn't
    // matter here, the peer leaves with the runtime in any case.
    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::async<finalize_here_action>(peer).get(ec);
    hpx::supervision::finalize();
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_fence_releases_observer(peers.front());
    }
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
