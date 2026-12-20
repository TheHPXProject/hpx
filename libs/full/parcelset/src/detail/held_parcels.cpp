//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/parcelset/decode_parcels.hpp>
#include <hpx/parcelset/detail/held_parcels.hpp>
#include <hpx/parcelset/parcelhandler.hpp>

#include <cstddef>
#include <utility>

namespace hpx::parcelset::detail {

    bool holds_received_parcels() noexcept
    {
        // (without a distributed runtime nothing is received)
        parcelhandler const* ph = get_parcel_handler_ptr();
        return ph != nullptr && ph->holds_until_running();
    }

    bool hold_received_parcel(parcelset::parcel& p, std::size_t num_thread)
    {
        parcelhandler* ph = get_parcel_handler_ptr();
        if (ph == nullptr || !ph->holds_until_running())
        {
            return false;
        }

        // A direct action is run on the thread that received it, it doesn't
        // need a thread of its own. The bootstrap of AGAS consists of direct
        // actions, and so do the replies to the requests this locality makes
        // while it starts: holding those would stop the startup.
        if (p.get_action_type() ==
            static_cast<int>(actions::action_flavor::direct_action))
        {
            return false;
        }

        // The parcel is moved into the held work only if it is held: it
        // isn't changed if the thread manager runs by now.
        return ph->hold_until_running([&]() -> hpx::move_only_function<void()> {
            LPT_(debug).format(
                "hold_received_parcel: holding parcel until the thread "
                "manager runs: {}",
                p.parcel_id());

            // Its arguments are complete (it is held by
            // schedule_received_parcel), so it is scheduled the way
            // handle_received_parcels schedules the first parcel of a
            // message: on the releasing thread, a plain action creates a
            // thread of its own.
            return [p = HPX_MOVE(p), num_thread]() mutable {
                schedule_received_parcel(HPX_MOVE(p), num_thread);
            };
        });
    }
}    // namespace hpx::parcelset::detail

#endif
