//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality that initializes supervision registers its registry name before
// its discovery pass, so peers may join it and watch it with their failure
// detection while that pass still runs. The pass may hold for half of
// init_params::discovery_timeout (if a candidate never registers its name),
// which can be much longer than the peers' detection window, and the
// heartbeat starts only once the pass returned. The initializing locality
// must not look silent to its peers meanwhile: none of them may fence it.
//
// Runs on two localities (SPMD). Locality 1 initializes with a candidate
// that never registers, so that its discovery pass takes many detection
// windows. Locality 0, already initialized, joins locality 1 as soon as its
// name is registered, and checks that it never fences it.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

    // Short, so that a silent locality is fenced within a few seconds: about
    // two of these (see failure_detection_loop()).
    constexpr std::chrono::milliseconds test_poll_timeout{1000};

    // Locality 1's discovery pass holds for half of this, many times the
    // detection window above.
    constexpr std::chrono::seconds long_discovery_timeout{24};

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{120};

    // No locality of this test has this id, so no registry is ever
    // registered under its name.
    constexpr std::uint32_t never_registering_locality_id = 1000;

    // The one other locality of this two-locality test.
    hpx::id_type other_locality()
    {
        std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
        HPX_TEST_EQ(remote.size(), static_cast<std::size_t>(1));
        return remote.empty() ? hpx::invalid_id : remote.front();
    }

    // Whether this locality fenced the given one: its local state latched
    // event::failed.
    bool is_fenced(hpx::id_type const& locality)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(locality, ec);
        return !ec && state.last_event == hpx::supervision::event::failed;
    }

    // Whether the registry name of the given locality is registered.
    bool registry_name_registered(hpx::id_type const& locality)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::id_type const id = hpx::agas::resolve_name(hpx::launch::sync,
            hpx::supervision::registry_name(
                hpx::naming::get_locality_id_from_id(locality)),
            ec);
        return !ec && id;
    }
}    // namespace

// Whether supervision on the locality this is called on is initialized,
// asked by locality 0 to learn when locality 1's init() returned.
bool supervision_is_initialized()
{
    return hpx::supervision::is_initialized();
}
HPX_PLAIN_ACTION(supervision_is_initialized, supervision_is_initialized_action)

// Locality 1: initializes with a discovery pass that holds for half of
// long_discovery_timeout.
void initialize_slowly(hpx::id_type const& other)
{
    using hpx::supervision::discovery_policy;

    auto const start = std::chrono::steady_clock::now();
    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync,
            {.discovery = discovery_policy::only({other,
                 hpx::naming::get_id_from_locality_id(
                     never_registering_locality_id)}),
                .discovery_timeout = long_discovery_timeout});
    HPX_TEST(handle);

    // The pass held for as long as it should, the scenario this test is
    // about did happen.
    HPX_TEST(std::chrono::steady_clock::now() - start >=
        long_discovery_timeout / 2 - std::chrono::seconds(1));
}

// Locality 0: joins locality 1 while it initializes, and watches it until its
// init() returned.
void watch_initializing_peer(
    hpx::supervision::registry const& handle, hpx::id_type const& other)
{
    // Joining needs locality 1's registry name to be registered, which it
    // is right before its discovery pass starts.
    auto deadline = std::chrono::steady_clock::now() + test_deadline;
    while (!registry_name_registered(other) &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    HPX_TEST(registry_name_registered(other));

    // Failure detection on this locality watches locality 1 from here on.
    hpx::error_code ec(hpx::throwmode::lightweight);
    handle.join(hpx::launch::sync, other, ec);
    HPX_TEST(!ec);

    // Check whether locality 1 gets fenced until its init() returned, many
    // detection windows from now.
    bool fenced = false;
    deadline = std::chrono::steady_clock::now() + test_deadline;
    while (!hpx::async<supervision_is_initialized_action>(other).get() &&
        std::chrono::steady_clock::now() < deadline)
    {
        fenced = fenced || is_fenced(other);
        hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    HPX_TEST(hpx::async<supervision_is_initialized_action>(other).get());
    HPX_TEST(!fenced && !is_fenced(other));
}

int hpx_main()
{
    hpx::id_type const other = other_locality();

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);

    if (hpx::get_locality_id() == 0)
    {
        // Joins nobody, locality 1 isn't initialized yet.
        hpx::supervision::registry const handle =
            hpx::supervision::init(hpx::launch::sync,
                {.discovery = hpx::supervision::discovery_policy::none()});

        // locality 0 is initialized from here on
        hpx::distributed::barrier::synchronize();

        watch_initializing_peer(handle, other);
    }
    else
    {
        hpx::distributed::barrier::synchronize();

        initialize_slowly(other);
    }

    // both are initialized, and done
    hpx::distributed::barrier::synchronize();
    hpx::supervision::finalize();
    hpx::distributed::barrier::synchronize();

    return hpx::finalize();
}

int main(int argc, char* argv[])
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
