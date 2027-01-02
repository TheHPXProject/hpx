//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/parcelset/detail/parcel_await.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parcelset {

    // Send a received parcel on, whose object has migrated away from here:
    // AGAS knows where the object is now. The sender of the parcel doesn't
    // learn about a failure, its own send succeeded: those who wait for the
    // parcel get the error, as for a parcel sent without a write handler (see
    // parcelhandler::make_write_handler). This doesn't throw.
    HPX_CXX_EXPORT HPX_EXPORT void route_migrated_parcel(parcel p) noexcept;

    // The locality a parcel goes to may leave while the parcel waits for its
    // arguments. If its object has migrated away from there before, AGAS knows
    // where it is now. Returns whether the parcel was routed.
    HPX_CXX_EXPORT HPX_EXPORT bool route_if_disconnected(
        parcel& p, write_handler_type& f);

    // Continue a send on a new HPX thread: send(parcel(s), handler(s)) runs
    // there, and takes both by moving them out. Parcels and Handlers are
    // either one parcel and its handler, or a vector of each. This doesn't
    // throw: if the thread can't be created (the runtime is stopping), or if
    // send throws before it took them, the handler(s) get the error.
    HPX_CXX_EXPORT template <typename Parcels, typename Handlers, typename F>
    void reschedule_send(char const* name, Parcels&& parcels,
        Handlers&& handlers, F&& send, threads::thread_priority const priority,
        threads::thread_stacksize const stacksize) noexcept
    {
        static_assert(
            !std::is_reference_v<Parcels> && !std::is_reference_v<Handlers>,
            "the parcels and their handlers have to be moved in");

        // shared with the thread function, which is destroyed with everything
        // it holds if the thread isn't created
        using pending_type = std::pair<Parcels, Handlers>;
        std::shared_ptr<pending_type> pending;

        hpx::detail::try_catch_exception_ptr(
            [&] {
                // moves (see the assertion above) only once the memory is there
                pending = std::make_shared<pending_type>(
                    HPX_FORWARD(Parcels, parcels),
                    HPX_FORWARD(Handlers, handlers));

                threads::thread_init_data data(
                    threads::make_thread_function_nullary(
                        [pending, send = HPX_FORWARD(F, send)]() mutable {
                            hpx::detail::try_catch_exception_ptr(
                                [&] {
                                    send(HPX_MOVE(pending->first),
                                        HPX_MOVE(pending->second));
                                },
                                [&](std::exception_ptr const& ep) {
                                    // handlers that were taken are empty
                                    detail::complete_with_error(
                                        pending->first, pending->second, ep);
                                });
                        }),
                    name, priority, threads::thread_schedule_hint(), stacksize,
                    threads::thread_schedule_state::pending, true);
                threads::register_thread(data);
            },
            [&](std::exception_ptr const& ep) {
                if (pending)
                {
                    detail::complete_with_error(
                        pending->first, pending->second, ep);
                }
                else
                {
                    detail::complete_with_error(parcels, handlers, ep);
                }
            });
    }
}    // namespace hpx::parcelset

#endif
