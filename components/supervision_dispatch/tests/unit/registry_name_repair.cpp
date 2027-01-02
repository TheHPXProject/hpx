//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality that fences a peer removes the peer's registry name for the whole
// cluster if the peer doesn't answer the unregistration of its observers (see
// server::registry::unregister_lost_peer_name()). That also happens to a live
// peer that is only cut off from the fencing locality. The heartbeat of every
// locality therefore checks that its own registry name is still bound, and
// binds it again if it is missing. This test checks that:
//   - a removed name, of this locality or of a peer, is bound again to the
//     same registry within a few heartbeat intervals;
//   - a name that is bound to something else meanwhile is left alone, and
//     repaired only once it is unbound again;
//   - a locality that finalized does not bind its name again, even if its
//     name was removed right before it finalized;
//   - after the locality initialized again, the name of its new registry is
//     repaired as well.
//
// The removal by a fencing locality is simulated by unregistering the name
// directly through AGAS, which is what unregister_lost_peer_name() does.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace {

    // Short, so that heartbeats (a quarter of it) come every 250 ms.
    constexpr std::chrono::milliseconds test_poll_timeout{1000};
    constexpr std::chrono::milliseconds heartbeat_interval =
        test_poll_timeout / 4;

    // generous, for Debug builds on loaded CI machines; a repair normally
    // takes about one heartbeat interval
    constexpr std::chrono::seconds test_deadline{30};

    // How long a name is watched to make sure that it is not bound again:
    // several heartbeat intervals, each of which would have repaired it.
    constexpr auto watch_period = 8 * heartbeat_interval;

    template <typename F>
    bool wait_until(F&& f)
    {
        auto const deadline = std::chrono::steady_clock::now() + test_deadline;
        while (!f())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return true;
    }

    // Whether f() holds during the whole watch_period.
    template <typename F>
    bool holds_for_watch_period(F&& f)
    {
        auto const end = std::chrono::steady_clock::now() + watch_period;
        while (std::chrono::steady_clock::now() < end)
        {
            if (!f())
            {
                return false;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return true;
    }

    std::string registry_name_of(std::uint32_t const locality_id)
    {
        return hpx::supervision::registry_name(locality_id);
    }

    // Resolves a name; an invalid id means the name is not registered.
    hpx::id_type resolve(std::string const& name)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::id_type id = hpx::agas::resolve_name(hpx::launch::sync, name, ec);
        return ec ? hpx::invalid_id : id;
    }

    // Removes a name, as a locality that fenced its owner does.
    void remove(std::string const& name)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::agas::unregister_name(hpx::launch::sync, name, ec);
    }

    // The name is bound again, to the same registry, once it was removed.
    void test_repair(std::uint32_t const locality_id)
    {
        std::string const name = registry_name_of(locality_id);
        hpx::id_type const registry_id = resolve(name);
        HPX_TEST(registry_id);
        HPX_TEST_EQ(
            hpx::naming::get_locality_id_from_id(registry_id), locality_id);

        remove(name);
        HPX_TEST(wait_until([&] { return resolve(name) == registry_id; }));
    }

    // A name bound to something else is never taken away, and repaired once
    // it is unbound again.
    void test_no_clobber(std::uint32_t const locality_id)
    {
        std::string const name = registry_name_of(locality_id);
        hpx::id_type const registry_id = resolve(name);
        HPX_TEST(registry_id);

        // Some other id, here the id of this locality. The owner's heartbeat
        // may repair the name between the removal and the binding below, so
        // try until the binding is made.
        hpx::id_type const other = hpx::find_here();
        HPX_TEST(other != registry_id);
        HPX_TEST(wait_until([&] {
            remove(name);
            hpx::error_code ec(hpx::throwmode::lightweight);
            return hpx::agas::register_name(
                       hpx::launch::sync, name, other, ec) &&
                !ec;
        }));

        HPX_TEST(
            holds_for_watch_period([&] { return resolve(name) == other; }));

        remove(name);
        HPX_TEST(wait_until([&] { return resolve(name) == registry_id; }));
    }

    // A locality that finalized does not bind its name again.
    void test_no_repair_after_finalize(std::uint32_t const locality_id)
    {
        std::string const name = registry_name_of(locality_id);
        HPX_TEST(holds_for_watch_period([&] { return !resolve(name); }));
    }
}    // namespace

int hpx_main()
{
    std::vector<hpx::id_type> const remote_localities =
        hpx::find_remote_localities();
    HPX_TEST(!remote_localities.empty());
    if (remote_localities.empty())
    {
        return hpx::finalize();
    }

    bool const is_driver = (hpx::get_locality_id() == 0);
    std::uint32_t const peer_id =
        hpx::naming::get_locality_id_from_id(remote_localities.front());

    // On both sides, before init() starts the heartbeat.
    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);

    HPX_TEST_NO_THROW(hpx::supervision::init(hpx::launch::sync));
    hpx::distributed::barrier::synchronize();

    // The registry of the peer's first init() cycle.
    hpx::id_type first_peer_registry;
    if (is_driver)
    {
        // This locality's own name, and the peer's.
        test_repair(hpx::get_locality_id());
        test_repair(peer_id);
        test_no_clobber(peer_id);

        first_peer_registry = resolve(registry_name_of(peer_id));
        HPX_TEST(first_peer_registry);

        // Remove the peer's name right before it finalizes: whether or not
        // its heartbeat repairs it before, it must not be bound afterwards.
        remove(registry_name_of(peer_id));
    }
    hpx::distributed::barrier::synchronize();

    if (!is_driver)
    {
        hpx::supervision::finalize();
    }
    hpx::distributed::barrier::synchronize();

    if (is_driver)
    {
        test_no_repair_after_finalize(peer_id);
    }
    hpx::distributed::barrier::synchronize();

    // A new init() cycle on the peer, with a new registry.
    if (!is_driver)
    {
        HPX_TEST_NO_THROW(hpx::supervision::init(hpx::launch::sync));
    }
    hpx::distributed::barrier::synchronize();

    if (is_driver)
    {
        hpx::id_type const second_peer_registry =
            resolve(registry_name_of(peer_id));
        HPX_TEST(second_peer_registry);
        HPX_TEST(second_peer_registry != first_peer_registry);

        // Release the first registry, nothing refers to it anymore.
        first_peer_registry = hpx::invalid_id;

        test_repair(peer_id);
    }
    hpx::distributed::barrier::synchronize();

    hpx::supervision::finalize();

    return hpx::finalize();
}

int main(int const argc, char* argv[])
{
    int const result = hpx::init(argc, argv);

    // non-console localities may see the runtime being shutdown before they
    // call finalize, causing an error to be reported that can be ignored.
    HPX_TEST(result == 0 || result == -1);

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
