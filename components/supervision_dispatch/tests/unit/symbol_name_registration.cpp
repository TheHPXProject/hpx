//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Acceptance check: a sentinel or registry client can register its id with
// AGAS under a name pinned to the locality actually hosting its underlying
// server component, and unregister that name again, with no compile/link
// errors and no leftover AGAS state. This test only exercises the
// registration plumbing itself with explicit, manually-supplied peers; it
// deliberately never exercises name-based discovery/fan-out, init() is only
// run without discovery.

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <cstdint>
#include <string>
#include <vector>

// ============================================================================
// Test Cases
// ============================================================================

// register_name() must succeed and register the registry's id under the name
// for the locality derived from the registry's own id. All of these names are
// kept by locality 0 (see hpx::supervision::registry_name()).
void test_registry_register_name()
{
    hpx::id_type const target = hpx::find_here();

    hpx::supervision::registry r(target);

    bool const registered = r.register_name(hpx::launch::sync);
    HPX_TEST(registered);

    std::uint32_t const locality_id =
        hpx::naming::get_locality_id_from_id(r.get_locality());
    HPX_TEST_EQ(locality_id, hpx::naming::get_locality_id_from_id(target));

    std::string const expected_name =
        "/0/supervision_dispatch/registry/" + std::to_string(locality_id);
    HPX_TEST_EQ(r.registered_name(), expected_name);
    HPX_TEST_EQ(hpx::supervision::registry_name(locality_id), expected_name);

    // the name resolves to this very registry
    HPX_TEST_EQ(
        hpx::agas::resolve_name(hpx::launch::sync, expected_name), r.get_id());

    r.unregister_name(hpx::launch::sync);
}

// Registering, unregistering, and then registering a freshly constructed
// registry under the very same pinned name (both instances live on the same
// locality, so they are assigned the same name) must succeed without error,
// confirming that unregister_name() actually removed the prior registration
// from AGAS rather than leaving it dangling.
void test_registry_register_unregister_cycle()
{
    hpx::id_type const here = hpx::find_here();

    {
        hpx::supervision::registry r(here);
        HPX_TEST(r.register_name(hpx::launch::sync));
        r.unregister_name(hpx::launch::sync);
    }

    hpx::supervision::registry r2(here);
    HPX_TEST(r2.register_name(hpx::launch::sync));
    r2.unregister_name(hpx::launch::sync);
}

// Same as test_registry_register_name(), but using the asynchronous
// overloads of register_name()/unregister_name().
void test_registry_register_name_async()
{
    hpx::supervision::registry r(hpx::find_here());

    hpx::future<bool> f = r.register_name();
    HPX_TEST(f.get());

    hpx::future<hpx::id_type> unreg_f = r.unregister_name();
    unreg_f.get();
}

// init() must publish its own registry under this locality's name even if a
// registry of an earlier cycle is still bound to it, as happens when that
// cycle's finalize() couldn't reach locality 0 to unregister the name. The
// stale binding is replaced rather than left in place, which would make the
// cycle active with a registry the published name doesn't identify.
void test_init_replaces_stale_name()
{
    hpx::id_type const here = hpx::find_here();
    std::string const name =
        hpx::supervision::registry_name(hpx::get_locality_id());

    // Bound directly, not with register_name(), so that nothing unregisters
    // the name when the client goes away: the binding outlives it, as one
    // left over by a finalize() that couldn't unregister it does.
    hpx::id_type stale_id;
    {
        hpx::supervision::registry stale(here);
        stale_id = stale.get_id();
        HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, stale_id));
    }

    hpx::supervision::registry const active =
        hpx::supervision::init(hpx::launch::sync,
            hpx::supervision::init_params{
                .discovery = hpx::supervision::discovery_policy::none()});

    hpx::id_type const bound = hpx::agas::resolve_name(hpx::launch::sync, name);
    HPX_TEST_EQ(bound, active.get_id());
    HPX_TEST_NEQ(bound, stale_id);

    hpx::supervision::finalize();

    // finalize() unregistered the name of the registry it published
    HPX_TEST(!hpx::agas::resolve_name(hpx::launch::sync, name));
}

// ============================================================================
// Main Test Entry Point
// ============================================================================
int hpx_main()
{
    test_registry_register_name();
    test_registry_register_unregister_cycle();
    test_registry_register_name_async();
    test_init_replaces_stale_name();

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
