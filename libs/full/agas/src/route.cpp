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
#include <hpx/modules/format.hpp>
#include <hpx/modules/logging.hpp>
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
        std::uint64_t offset,
        [[maybe_unused]] hpx::naming::gid_type const& reply_id)
    {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
        // the call may be waiting for a locality the object has left
        if (reply_id)
        {
            hpx::parcelset::detail::call_was_forwarded(reply_id, gid,
                hpx::naming::get_locality_id_from_gid(addr.locality_));
        }
#endif

        hpx::agas::update_cache_entry(gid, addr, count, offset);
    }
}    // namespace hpx::detail

HPX_PLAIN_ACTION_ID(hpx::detail::update_agas_cache, update_agas_cache_action,
    hpx::actions::update_agas_cache_action_id)

namespace hpx::agas::server {

    namespace {

        // Resolve the destination of the parcel, throws if it can't be
        // resolved
        primary_namespace::resolved_type resolve_destination(
            primary_namespace& server, parcelset::parcel& p)
        {
            naming::gid_type const& gid = p.destination();
            naming::address& addr = p.addr();
            primary_namespace::resolved_type cache_address;

            std::unique_lock<primary_namespace::mutex_type> l(server.mutex());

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

                return cache_address;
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

            return cache_address;
        }
    }    // namespace

    void route_impl(primary_namespace& server, parcelset::parcel&& p)
    {
        LPT_(debug).format("agas::server::route_impl: {}", p.parcel_id());

        // This runs the route action, whose caller doesn't wait for it. The
        // parcel's continuation is waited for, though, usually by the future
        // of a call on another locality. If the destination can't be
        // resolved, nothing else will complete that continuation: the error
        // goes to it instead (see parcel::trigger_continuation_error). A
        // parcel without a continuation rethrows the error, as before. Once
        // the destination is known, the parcel is handed on: the parcel layer
        // doesn't throw, and passes a failed send on to those who wait for the
        // parcel (see parcelhandler::invoke_if_not_default_handler).
        primary_namespace::resolved_type cache_address;
        std::exception_ptr const error = hpx::detail::try_catch_exception_ptr(
            [&] {
                cache_address = resolve_destination(server, p);
                return std::exception_ptr();
            },
            [](std::exception_ptr const& ep) { return ep; });
        if (error)
        {
            if (!p.trigger_continuation_error(error))
            {
                std::rethrow_exception(error);
            }
            return;
        }

        hpx::id_type const source = p.source_id();
        naming::gid_type const reply_id =
            naming::detail::get_stripped_gid(p.continuation_id());

        // either send the parcel on its way or execute actions locally
        if (naming::get_locality_id_from_gid(p.addr().locality_) ==
            agas::get_locality_id())
        {
            // destination is local
            if (p.schedule_action())
            {
                // object was migrated, route again
                hpx::parcelset::route_migrated_parcel(HPX_MOVE(p));
            }
        }
        else
        {
            // destination is remote
            hpx::parcelset::put_parcel(HPX_MOVE(p));
        }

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

                // Best effort, the parcel was handed on already: a failure
                // (the source may be gone) mustn't end this locality, the
                // source resolves the id again next time.
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        hpx::post<update_agas_cache_action>(
                            source, id, address, g.count, g.offset, reply_id);
                    },
                    [&](std::exception_ptr const& ep) {
                        parcelset::detail::log_message(
                            hpx::util::logging::level::warning, [&] {
                                return hpx::util::format(
                                    "agas::server::route_impl: updating the "
                                    "cache of {} failed: {}",
                                    source, hpx::get_error_what(ep));
                            });
                    });
            }
        }
    }
}    // namespace hpx::agas::server

#endif
