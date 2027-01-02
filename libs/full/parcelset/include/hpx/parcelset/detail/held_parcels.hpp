//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Parcels that arrive before their actions can be run.
//
// The parcelports of a locality receive parcels before its thread manager
// runs: the bootstrap parcelport is started while the runtime is constructed,
// as AGAS needs it to register the locality. Direct actions (the ones of the
// bootstrap, the replies to this locality's own requests) are run right away
// on the thread of the parcelport, which is fine. Every other action needs an
// HPX thread of its own, which can't be created yet: the queues of the
// scheduler are created by its worker threads when they start.
//
// A locality whose startup is synchronized with the others doesn't receive
// such parcels that early, but a locality that connects to a running
// application (hpx::runtime_mode::connect) is known to all others as soon as
// the AGAS root has registered it: everybody may send it actions from then on,
// for instance a lookup of a name its symbol namespace stores.
//
// Those parcels are held by the parcelhandler until the thread manager runs,
// together with the notifications the AGAS root sends to the localities that
// register while it starts (see parcelhandler::hold_until_running), and are
// scheduled after that. Waiting for the
// thread manager on the thread of the parcelport instead (as
// hpx::detail::call_async does) would keep that thread from receiving the
// parcels of the bootstrap, which the thread manager waits for.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/parcelset/parcelset_fwd.hpp>

#include <cstddef>

namespace hpx::parcelset::detail {

    // Returns whether received parcels whose actions need a thread of their
    // own are held (see parcelhandler::holds_until_running). It is a hint
    // only: hold_received_parcel decides.
    HPX_CXX_EXPORT HPX_EXPORT bool holds_received_parcels() noexcept;

    // Takes the given (complete) parcel if its action can't be scheduled yet,
    // and keeps it in the parcelhandler until the thread manager runs
    // (parcelhandler::hold_until_running), returns true then. Returns false
    // if the parcel can be scheduled right away (it isn't changed then): it
    // is a direct action, or the thread manager runs.
    HPX_CXX_EXPORT HPX_EXPORT bool hold_received_parcel(
        parcelset::parcel& p, std::size_t num_thread);
}    // namespace hpx::parcelset::detail

#endif
