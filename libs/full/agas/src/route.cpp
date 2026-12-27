//  Copyright (c) 2011 Vinay C Amatya
//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/timing.hpp>

#include <hpx/agas/addressing_service.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <mutex>
#include <utility>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::detail {

    void update_agas_cache(hpx::naming::gid_type const& gid,
        hpx::naming::address const& addr, std::uint64_t count,
        std::uint64_t offset)
    {
        hpx::agas::update_cache_entry(gid, addr, count, offset);
    }
}    // namespace hpx::detail

HPX_PLAIN_ACTION_ID(hpx::detail::update_agas_cache, update_agas_cache_action,
    hpx::actions::update_agas_cache_action_id)

namespace hpx::agas::server {

    namespace {

        // Resolve the destination of the parcel and send it on its way, sets
        // handed_on once something else holds the parcel (see route_impl)
        void route_parcel(
            primary_namespace& server, parcelset::parcel&& p, bool& handed_on)
        {
            naming::gid_type const& gid = p.destination();
            naming::address& addr = p.addr();
            primary_namespace::resolved_type cache_address;

            // resolve destination addresses, we should be able to resolve all
            // of them, otherwise it's an error
            {
                std::unique_lock<primary_namespace::mutex_type> l(
                    server.mutex());

                error_code& ec = throws;

                // wait for any migration to be completed
                if (naming::detail::is_migratable(gid))
                {
                    server.wait_for_migration_locked(l, gid, ec);
                }

                cache_address = server.resolve_gid_locked(l, gid, ec);

                if (ec || hpx::get<0>(cache_address) == naming::invalid_gid)
                {
                    l.unlock();

                    HPX_THROWS_IF(ec, hpx::error::no_success,
                        "primary_namespace::route",
                        "can't route parcel to unknown gid: {}", gid);

                    return;
                }

                // retain don't store in cache flag
                if (!naming::detail::store_in_cache(gid) &&
                    !naming::is_locality(gid))
                {
                    naming::detail::set_dont_store_in_cache(
                        hpx::get<0>(cache_address));
                }

                gva const g = hpx::get<1>(cache_address)
                                  .resolve(gid, hpx::get<0>(cache_address));

                addr.locality_ = g.prefix;
                addr.type_ = g.type;
                addr.address_ = g.lva();
            }

            hpx::id_type const source = p.source_id();

            // either send the parcel on its way or execute actions locally
            if (naming::get_locality_id_from_gid(addr.locality_) ==
                agas::get_locality_id())
            {
                // destination is local
                if (p.schedule_action())
                {
                    // object was migrated, route again
                    agas::route(HPX_MOVE(p),
                        &hpx::parcelset::detail::parcel_route_handler,
                        threads::thread_priority::normal);
                }
            }
            else
            {
                // destination is remote
                hpx::parcelset::put_parcel(HPX_MOVE(p));
            }
            handed_on = true;

            runtime const& rt = get_runtime();
            if (rt.get_state() < hpx::state::pre_shutdown)
            {
                // asynchronously update cache on source locality update remote
                // cache if the id is not flagged otherwise
                naming::gid_type const& id = hpx::get<0>(cache_address);
                if (id && naming::detail::store_in_cache(id))
                {
                    gva const& g = hpx::get<1>(cache_address);
                    naming::address address(g.prefix, g.type, g.lva());

                    HPX_ASSERT(naming::is_locality(source));

                    hpx::post<update_agas_cache_action>(
                        source, id, address, g.count, g.offset);
                }
            }
        }
    }    // namespace

    void route_impl(primary_namespace& server, parcelset::parcel&& p)
    {
        LPT_(debug).format("agas::server::route_impl: {}", p.parcel_id());

        // This runs the route action, its caller doesn't wait for it: an
        // exception from here ends this locality (see hpx::report_error).
        // The parcel's continuation is waited for, though, usually by the
        // future of a call on another locality. If routing fails before the
        // parcel was handed on (its destination can't be resolved, or
        // sending it fails before the parcel layer took it), nothing else
        // will complete that continuation: the error is passed to it instead
        // (see parcel::trigger_continuation_error). A failure once the parcel
        // was handed on is not the parcel's (the parcel layer completes it,
        // see parcelhandler::invoke_if_not_default_handler), it is thrown as
        // before, as is the error if the parcel has no continuation.
        parcelset::parcel const held = p;
        bool handed_on = false;
        try
        {
            route_parcel(server, HPX_MOVE(p), handed_on);
        }
        catch (...)
        {
            std::exception_ptr const ep = std::current_exception();

            // The parcel layer marks the parcel once it took it (see
            // parcel::set_accepted); handed_on covers the paths that don't
            // go through it (a local action that was scheduled).
            if (handed_on || held.accepted())
            {
                throw;
            }

            bool passed_on = false;
            try
            {
                passed_on = held.trigger_continuation_error(ep);
            }
            catch (...)
            {
                // the original error is rethrown below, this one is logged
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        LPT_(error).format(
                            "agas::server::route_impl: routing {} failed, "
                            "and passing the error to its continuation "
                            "failed: {}",
                            held.parcel_id(),
                            hpx::get_error_what(std::current_exception()));
                    },
                    [](std::exception_ptr const&) {});
            }

            if (!passed_on)
            {
                std::rethrow_exception(ep);
            }

            // the error was delivered, logging it mustn't end this locality
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    LPT_(info).format(
                        "agas::server::route_impl: routing {} failed, the "
                        "error was passed to its continuation: {}",
                        held.parcel_id(), hpx::get_error_what(ep));
                },
                [](std::exception_ptr const&) {});
        }
    }
}    // namespace hpx::agas::server

#endif
