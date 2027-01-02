//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Resolving a locality whose prefix was freed has to report that it was
// disconnected, while a prefix that was never allocated still resolves to
// empty endpoints.

#include <hpx/config.hpp>
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/init_runtime_local.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdint>
#include <string>

namespace {

    std::uint32_t const allocated_prefix = 7;

    bool reports_disconnected(hpx::agas::server::locality_namespace& ns,
        hpx::naming::gid_type const& locality)
    {
        try
        {
            ns.resolve_locality(locality);
            return false;
        }
        catch (hpx::exception const& e)
        {
            return hpx::parcelset::is_locality_lost_error(e) &&
                e.get_error() == hpx::error::locality_was_disconnected;
        }
    }
}    // namespace

int hpx_main()
{
    using hpx::agas::server::locality_namespace;
    using hpx::naming::gid_type;

    locality_namespace ns(nullptr);
    hpx::parcelset::endpoints_type endpoints;
    endpoints.emplace("test", hpx::parcelset::locality());

    gid_type const locality =
        hpx::naming::get_gid_from_locality_id(allocated_prefix);
    HPX_TEST_EQ(ns.allocate(endpoints, 1, 1, locality), allocated_prefix);

    // While the locality is registered, resolving it succeeds.
    HPX_TEST_EQ(ns.resolve_locality(locality).size(), endpoints.size());

    HPX_TEST(ns.free(locality));
    HPX_TEST(reports_disconnected(ns, locality));

    // A prefix that was never allocated isn't a disconnected locality.
    HPX_TEST(
        ns.resolve_locality(
              hpx::naming::get_gid_from_locality_id(allocated_prefix + 1))
            .empty());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
