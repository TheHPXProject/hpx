//  Copyright (c) 2026 The STE||AR-Group
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file outstanding_call.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/naming_base.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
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

        // Has to be called before the parcel is sent. Returns false if the
        // locality is about to leave (see finish_calls_to_leaving_locality):
        // the call is completed with an error then, and must not be sent.
        bool track(std::uint32_t locality_id);

        // As track, for a call to an object that can be migrated: the
        // locality the call is executed on is the one the object lives on,
        // which may change while the parcel is on its way (it is forwarded
        // then). Whether the loss of a locality affects the call is decided
        // once it happens, by looking up where the object lives (see
        // set_object_locality_resolver).
        //
        // The parcel may be sent to a locality the object has left already.
        // The loss of that one affects the call as well, until the parcel was
        // forwarded (see call_was_sent).
        void track_object(naming::gid_type const& object);

        // The id of the LCO that receives the reply, has to be set before the
        // call is tracked.
        void set_reply_id(naming::gid_type const& id) noexcept
        {
            reply_id_ = naming::detail::get_stripped_gid(id);
        }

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
        friend HPX_EXPORT void call_was_sent(
            naming::gid_type const&, naming::gid_type const&, std::uint32_t);
        friend HPX_EXPORT bool finish_calls_to_leaving_locality(
            std::uint32_t, std::chrono::steady_clock::duration);

        // Completes the tracked calls pred selects, see
        // abandon_outstanding_calls()
        template <typename Pred, typename MakeException>
        static void abandon(Pred&& pred, MakeException&& make_exception);

        virtual void add_call_reference() noexcept = 0;
        virtual void release_call_reference() noexcept = 0;
        virtual void complete_abandoned(std::exception_ptr e) = 0;

        void unlink(outstanding_call*& first) noexcept;

        // Links the call into its list. Abandons it right away if this
        // locality has left the others already (see
        // abandon_all_outstanding_calls()), or if the locality it goes to is
        // leaving (see finish_calls_to_leaving_locality()).
        bool link();

        // Selects the list the call is kept in
        [[nodiscard]] static void const* list_key(
            naming::gid_type const& reply_id) noexcept
        {
            return reinterpret_cast<void const*>(
                static_cast<std::uintptr_t>(reply_id.get_lsb()));
        }

        [[nodiscard]] void const* list_key() const noexcept
        {
            return reply_id_ ? list_key(reply_id_) : this;
        }

        // Unlink the call and mark it as abandoned if it was not claimed yet,
        // and if the object or the call is on the given locality. Returns
        // whether that was done.
        [[nodiscard]] bool claim_abandoned(
            std::uint32_t locality_id, bool object_lives_there) noexcept;

        // Returns whether the object the call goes to lives on the given
        // locality (see track_object).
        [[nodiscard]] bool object_lives_on(std::uint32_t locality_id) const;

        // Complete the given abandoned call with the given error, on a thread
        // of its own, and release the reference that was held for it.
        static void complete_abandoned_call(
            outstanding_call* call, std::exception_ptr const& e);

        // Abandon the given call to an object if the object lives on the
        // given locality, and release the reference that was held for it.
        static void abandon_object_call(outstanding_call* call,
            std::uint32_t locality_id, std::exception_ptr const& e);

        outstanding_call* prev_ = nullptr;
        outstanding_call* next_ = nullptr;

        // the object the call goes to (see track_object), if any
        naming::gid_type object_;
        naming::gid_type reply_id_;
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

    // The parcel of a call to an object that can be migrated is sent, or was
    // forwarded, to the given locality.
    HPX_CXX_EXPORT HPX_EXPORT void call_was_sent(
        naming::gid_type const& reply_id, naming::gid_type const& object,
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

    // The given locality is about to leave by itself (hpx::disconnect), it
    // still executes the calls it receives and answers them. Let it go only
    // once no call to it is on its way anymore, as it would drop one that
    // arrives after its threads have stopped, and nothing would complete that
    // call: calls tracked from now on are completed with
    // hpx::error::locality_was_disconnected right away, and this waits for the
    // replies to the ones made before, but not longer than the given time.
    // Returns whether all of them have arrived.
    //
    // Some calls may still wait forever if they reach the locality too late:
    //  - calls that aren't tracked at all, e.g. hpx::async_continue,
    //  - calls still open after the given time, e.g. because the action
    //    returned a future that nobody makes ready anymore.
    //
    // Calls to objects that can migrate are not waited for here, their parcels
    // are counted instead (see parcelhandler::stop_object_parcels).
    HPX_CXX_EXPORT HPX_EXPORT bool finish_calls_to_leaving_locality(
        std::uint32_t locality_id, std::chrono::steady_clock::duration timeout);

    // The given locality has left, and is recorded as disconnected: calls to it
    // fail when their parcels are sent. Forgets what
    // finish_calls_to_leaving_locality() has remembered.
    HPX_CXX_EXPORT HPX_EXPORT void leaving_locality_gone(
        std::uint32_t locality_id);

    // Set the function used to look up the locality an object lives on (see
    // outstanding_call::track_object). It returns naming::invalid_locality_id
    // if the object can't be found. AGAS sets it.
    HPX_CXX_EXPORT HPX_EXPORT void set_object_locality_resolver(
        std::uint32_t (*resolver)(naming::gid_type const& object));

    // Record that the given locality was lost (it was removed by
    // hpx::force_disconnect, or failure detection has fenced it), invoke the
    // handlers added by add_locality_lost_handler, and complete the calls
    // waiting for a reply from it (see abandon_outstanding_calls). The
    // locality has to be recorded as disconnected before. This is the one
    // place where the loss of a locality is handled, whoever detects it.
    //
    // This overload is for a loss that is final (hpx::force_disconnect: a
    // removed locality never comes back, as locality ids are not reused).
    HPX_CXX_EXPORT HPX_EXPORT void locality_lost(std::uint32_t locality_id);

    // The same, for a locality that failure detection has fenced in the
    // given epoch of its lifecycle. A loss of an epoch that a later one has
    // superseded already (locality_rejoined was called with a later epoch)
    // is ignored: nothing is recorded, no handler is invoked, and no call is
    // abandoned, the locality runs in the later epoch. The fence checks that
    // its epoch is the current one before, but the locality may join again
    // before the loss is recorded here; the order in which the two arrive
    // doesn't matter this way. Returns whether the loss was recorded.
    //
    // This relies on the epochs of a locality only ever going up: the
    // supervision state of a fenced locality stays as a tombstone, which a
    // join continues from (see registry::join).
    HPX_CXX_EXPORT HPX_EXPORT bool locality_lost(
        std::uint32_t locality_id, std::uint64_t epoch);

    // Add a function to be invoked by locality_lost for each lost locality.
    // AGAS ends the migrations started by the lost locality with it, for
    // instance, which nobody would end anymore otherwise.
    HPX_CXX_EXPORT HPX_EXPORT void add_locality_lost_handler(
        void (*handler)(std::uint32_t locality_id));

    // Tell that a parcelport has lost its connection to the given locality:
    // its transport found it unresponsive (e.g. by a heartbeat of its own),
    // or the locality left. Only a hint that the locality may have died:
    // nothing is recorded, and no call is abandoned. It may still run and be
    // reached through another parcelport. Invokes the handlers added by
    // add_locality_suspected_handler on the calling thread, which may be one
    // that progresses a transport.
    HPX_CXX_EXPORT HPX_EXPORT void locality_suspected(
        std::uint32_t locality_id);

    // Add a function to be invoked by locality_suspected. Failure detection
    // probes the locality at once (see supervision_dispatch). It must not
    // block: it may be invoked on a thread that progresses a transport.
    HPX_CXX_EXPORT HPX_EXPORT void add_locality_suspected_handler(
        void (*handler)(std::uint32_t locality_id));

    // Returns whether locality_lost was called for the given locality, and
    // locality_rejoined wasn't called since. A migration to a lost locality is
    // not committed, for instance.
    HPX_CXX_EXPORT HPX_EXPORT bool was_locality_lost(std::uint32_t locality_id);

    // Record that the given locality, which failure detection has fenced, has
    // joined again: it starts the given (new) epoch of its lifecycle, and is
    // no longer lost (was_locality_lost returns false for it again). A loss of
    // an earlier epoch that arrives later is ignored (see locality_lost).
    // Only a new epoch salvages a fenced locality, it is never a lost
    // locality's old epoch that continues. A locality removed by
    // hpx::force_disconnect never comes back, as locality ids are not reused.
    // Does nothing if the locality isn't recorded as lost, except for
    // remembering the epoch. The handlers of locality_lost are not invoked
    // again, and calls abandoned before stay abandoned.
    HPX_CXX_EXPORT HPX_EXPORT void locality_rejoined(
        std::uint32_t locality_id, std::uint64_t epoch);

    /// \endcond
}    // namespace hpx::parcelset::detail

#endif
