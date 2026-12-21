//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file outstanding_call.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#endif

namespace hpx::parcelset::detail {
    /// \cond NOINTERNAL

    // A call to another locality whose result has not arrived yet. Once its
    // parcel is sent only the reply completes it, so if the locality is
    // removed (hpx::force_disconnect) and the reply is lost, it has to be
    // completed by abandon_outstanding_calls.
    //
    // The reply, an error while sending the parcel, and the removal of the
    // locality may race for completing the call: whoever gets true from
    // claim_completion does it, the others must leave the call alone. All
    // tracked calls are kept in lists (and are kept alive by them), being in a
    // list means not being claimed yet.
    HPX_CXX_EXPORT class HPX_EXPORT outstanding_call
    {
    public:
        outstanding_call() = default;

        outstanding_call(outstanding_call const&) = delete;
        outstanding_call(outstanding_call&&) = delete;
        outstanding_call& operator=(outstanding_call const&) = delete;
        outstanding_call& operator=(outstanding_call&&) = delete;

        // Has to be called before the parcel is sent.
        void track(std::uint32_t locality_id);

        // Returns whether the caller has to complete this call. Always true
        // for a call that isn't tracked.
        [[nodiscard]] bool claim_completion();

        // Returns whether the call was completed because its locality was
        // removed. Its reply may still arrive.
        [[nodiscard]] bool was_abandoned() const noexcept
        {
            return abandoned_;
        }

    protected:
        virtual ~outstanding_call() = default;

    private:
        friend HPX_EXPORT void abandon_outstanding_calls(std::uint32_t);
        friend HPX_EXPORT void abandon_all_outstanding_calls();

        // Completes the tracked calls pred selects, see
        // abandon_outstanding_calls()
        template <typename Pred, typename MakeException>
        static void abandon(Pred&& pred, MakeException&& make_exception);

        virtual void add_call_reference() noexcept = 0;
        virtual void release_call_reference() noexcept = 0;
        virtual void complete_abandoned(std::exception_ptr e) = 0;

        void unlink(outstanding_call*& first) noexcept;

        outstanding_call* prev_ = nullptr;
        outstanding_call* next_ = nullptr;
        std::uint32_t locality_id_ = 0;
        bool tracked_ = false;
        bool linked_ = false;
        bool abandoned_ = false;
    };

    // Complete all calls waiting for a reply from the given locality with
    // hpx::error::locality_was_disconnected. Each call is completed by a thread
    // of its own, possibly after this function returned. The locality has to be
    // recorded as disconnected before: a call tracked after this returned then
    // fails when its parcel is sent.
    HPX_CXX_EXPORT HPX_EXPORT void abandon_outstanding_calls(
        std::uint32_t locality_id);

    // Complete all calls waiting for a reply from any other locality with
    // hpx::error::locality_was_disconnected, as abandon_outstanding_calls()
    // does for one locality. For a locality that has left all others (see
    // hpx::disconnect) or was removed (see hpx::force_disconnect): no reply
    // can be expected to reach it anymore. Calls tracked after
    // this was called are completed the same way right away, until
    // resume_outstanding_calls() is called. A reply still on its way when
    // this is called is dropped: the remote action may or may not have run.
    HPX_CXX_EXPORT HPX_EXPORT void abandon_all_outstanding_calls();

    // Ends the effect of abandon_all_outstanding_calls() on calls tracked from
    // now on, for a runtime that is started again in the same process.
    HPX_CXX_EXPORT HPX_EXPORT void resume_outstanding_calls() noexcept;

    /// \endcond
}    // namespace hpx::parcelset::detail

#endif
