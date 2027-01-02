//  Copyright (c) 2026 The STE||AR-Group
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading.hpp>

#include <hpx/parcelset_base/detail/outstanding_call.hpp>
#include <hpx/parcelset_base/locality_interface.hpp>
#include <hpx/parcelset_base/locality_lost_error.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace hpx::parcelset::detail {

    namespace {

        // The calls are spread over several lists, as every remote call is
        // added to and removed from one (see outstanding_call::list_key). The
        // data of an entry is the first call of the list.
        using call_lists = hpx::spinlock_pool<outstanding_call,
            HPX_HAVE_SPINLOCK_POOL_NUM, outstanding_call*>;

        // Set by abandon_all_outstanding_calls(): this locality left the
        // others, no reply can arrive anymore, so every call tracked from then
        // on is abandoned right away as well. Sequentially consistent, see
        // outstanding_call::track().
        std::atomic<bool> abandon_new_calls{false};

        // The localities that are about to leave, see
        // finish_calls_to_leaving_locality()
        struct leaving_localities
        {
            hpx::spinlock mtx;
            std::unordered_set<std::uint32_t> ids;

            // Whether there are any, so that a call doesn't have to take the
            // lock otherwise. Sequentially consistent for the same reason as
            // abandon_new_calls.
            std::atomic<bool> any{false};

            bool contains(std::uint32_t const locality_id)
            {
                if (!any.load(std::memory_order_seq_cst))
                {
                    return false;
                }
                std::lock_guard<hpx::spinlock> l(mtx);
                return ids.contains(locality_id);
            }
        };

        leaving_localities& get_leaving_localities()
        {
            static leaving_localities leaving;
            return leaving;
        }

        std::exception_ptr make_abandoned_exception(
            std::uint32_t const locality_id)
        {
            // names the locality: it is the one that is lost
            return with_lost_locality(
                HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
                    "abandon_outstanding_calls",
                    hpx::util::format("locality {} was disconnected or "
                                      "stopped responding before the result "
                                      "of a call to it arrived",
                        locality_id)),
                locality_id);
        }

        // These errors name no locality: it is this locality that left,
        // the one that was called isn't known to be lost.
        std::exception_ptr make_left_exception(std::uint32_t const locality_id)
        {
            // a call to an object that can migrate is bound to no locality
            // (see outstanding_call::track_object())
            if (locality_id == naming::invalid_locality_id)
            {
                return HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
                    "abandon_all_outstanding_calls",
                    "this locality was disconnected from all others before "
                    "the result of a call to a migratable object arrived");
            }
            return HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
                "abandon_all_outstanding_calls",
                hpx::util::format("this locality was disconnected from all "
                                  "others before the result of a call to "
                                  "locality {} arrived",
                    locality_id));
        }

        // Creating the exception allocates, which may fail. The calls it is
        // for have to be completed nevertheless, nothing else would do it:
        // returns that failure instead then.
        template <typename MakeException>
        std::exception_ptr make_exception_or_failure(
            MakeException&& make_exception,
            std::uint32_t const locality_id) noexcept
        {
            try
            {
                return make_exception(locality_id);
            }
            catch (...)
            {
                return std::current_exception();
            }
        }
    }    // namespace

    // Completes the calls pred selects with the exception make_exception
    // returns for their locality.
    template <typename Pred, typename MakeException>
    void outstanding_call::abandon(Pred&& pred, MakeException&& make_exception)
    {
        // Move the calls to a list of their own (linked through next_), as
        // completing them may run arbitrary code. The references held by the
        // lists go with them.
        outstanding_call* abandoned = nullptr;
        call_lists::for_each_entry([&](auto& list) {
            std::lock_guard<hpx::spinlock> l(list.mtx);
            for (outstanding_call* call = list.data; call != nullptr; /**/)
            {
                outstanding_call* const next = call->next_;
                if (pred(call))
                {
                    call->unlink(list.data);
                    call->abandoned_ = true;
                    call->next_ = abandoned;
                    abandoned = call;
                }
                call = next;
            }
        });

        // The calls of one locality share their exception, the list is in no
        // particular order though.
        std::uint32_t exception_locality_id = 0;
        std::exception_ptr e;
        auto exception_for = [&](outstanding_call const* call) {
            if (!e || exception_locality_id != call->locality_id_)
            {
                exception_locality_id = call->locality_id_;
                e = make_exception_or_failure(
                    make_exception, exception_locality_id);
            }
            return e;
        };

        auto complete = [](outstanding_call* call, std::exception_ptr e) {
            call->complete_abandoned(HPX_MOVE(e));
            call->release_call_reference();
        };

        // Completing a call may run continuations inline, which may wait for
        // another one of these calls: none of them may hold up the others, or
        // the caller. Each call is completed on a thread of its own, therefore.
        // The calls for which no thread could be created are collected here
        // (linked through next_ again), and completed inline only once all
        // others have been handed to their threads: a continuation that waits
        // for one of those can't keep it from being completed then.
        outstanding_call* inline_calls = nullptr;

        while (abandoned != nullptr)
        {
            outstanding_call* const call = abandoned;
            abandoned = call->next_;
            call->next_ = nullptr;

            try
            {
                hpx::post(complete, call, exception_for(call));
            }
            catch (...)
            {
                // no thread could be created
                call->next_ = inline_calls;
                inline_calls = call;
            }
        }

        // These are completed one after the other: a continuation of one of
        // them that waits for another one of them still blocks, as no thread
        // is left that could complete that one (the same as if no thread could
        // be created for any of the calls).
        while (inline_calls != nullptr)
        {
            outstanding_call* const call = inline_calls;
            inline_calls = call->next_;
            call->next_ = nullptr;

            complete(call, exception_for(call));
        }
    }

    bool outstanding_call::track(std::uint32_t const locality_id)
    {
        HPX_ASSERT(!tracked_);

        locality_id_ = locality_id;
        return link();
    }

    void outstanding_call::track_object(naming::gid_type const& object)
    {
        HPX_ASSERT(!tracked_);

        // The locality is set once the parcel is sent (see call_was_sent). The
        // credits of the id are not needed, its internal bits are (they tell
        // AGAS that the object can be migrated).
        locality_id_ = naming::invalid_locality_id;
        object_ = object;
        naming::detail::strip_credits_from_gid(object_);
        link();
    }

    bool outstanding_call::link()
    {
        tracked_ = true;
        add_call_reference();

        auto& list = call_lists::entry_for(list_key());
        std::unique_lock<hpx::spinlock> l(list.mtx);
        next_ = list.data;
        if (next_ != nullptr)
        {
            next_->prev_ = this;
        }
        list.data = this;
        linked_ = true;
        l.unlock();

        // If this locality has left the others already, the reply can't
        // arrive. Checked after linking the call: either the call is linked
        // before abandon_all_outstanding_calls() looks at its list, or this
        // sees the flag (both atomics are sequentially consistent). If both
        // happen, only the first to unlink the call completes it.
        if (abandon_new_calls.load(std::memory_order_seq_cst))
        {
            abandon(
                [this](outstanding_call const* call) { return call == this; },
                &make_left_exception);
        }
        // The same for a locality that is about to leave: either
        // finish_calls_to_leaving_locality() finds the call in its list and
        // waits for it, or this finds the locality.
        else if (!object_ && get_leaving_localities().contains(locality_id_))
        {
            std::exception_ptr const e = make_exception_or_failure(
                &make_abandoned_exception, locality_id_);
            if (claim_abandoned(locality_id_, false))
            {
                // The call isn't sent, so no late reply needs what would
                // receive it: it can be released (see was_abandoned()). Nobody
                // else looks at this call yet.
                abandoned_ = false;
                complete_abandoned_call(this, e);
            }
            return false;
        }
        return true;
    }

    // first is the head of the call's list, whose lock has to be held
    void outstanding_call::unlink(outstanding_call*& first) noexcept
    {
        HPX_ASSERT(linked_);

        if (prev_ != nullptr)
        {
            prev_->next_ = next_;
        }
        else
        {
            first = next_;
        }
        if (next_ != nullptr)
        {
            next_->prev_ = prev_;
        }
        prev_ = next_ = nullptr;
        linked_ = false;
    }

    bool outstanding_call::claim_completion()
    {
        if (!tracked_)
        {
            return true;
        }

        {
            auto& list = call_lists::entry_for(list_key());
            std::lock_guard<hpx::spinlock> l(list.mtx);
            if (!linked_)
            {
                return false;
            }
            unlink(list.data);
        }

        // the caller holds a reference of its own
        release_call_reference();
        return true;
    }

    bool outstanding_call::claim_abandoned(
        std::uint32_t const locality_id, bool const object_lives_there) noexcept
    {
        auto& list = call_lists::entry_for(list_key());
        std::lock_guard<hpx::spinlock> l(list.mtx);
        if (!linked_ || (!object_lives_there && locality_id_ != locality_id))
        {
            return false;
        }
        unlink(list.data);
        abandoned_ = true;
        return true;
    }

    namespace {

        // see set_object_locality_resolver: set (release) at startup, read
        // (acquire) by the threads checking calls once a locality is lost
        std::atomic<std::uint32_t (*)(naming::gid_type const&)>
            object_locality_resolver(nullptr);
    }    // namespace

    void set_object_locality_resolver(
        std::uint32_t (*resolver)(naming::gid_type const& object))
    {
        object_locality_resolver.store(resolver, std::memory_order_release);
    }

    bool outstanding_call::object_lives_on(
        std::uint32_t const locality_id) const
    {
        // The object can't be found anymore if the locality managing its id
        // was lost. The call is abandoned then, its parcel may have been
        // held back there.
        if (naming::get_locality_id_from_gid(object_) == locality_id)
        {
            return true;
        }

        auto const resolver =
            object_locality_resolver.load(std::memory_order_acquire);
        if (resolver == nullptr)
        {
            return false;
        }

        // An object can't migrate while an action invoked on it runs, as the
        // action pins it: the call is executed (or its result is sent) where
        // the object lives. The lookup waits for a migration of the object to
        // end. An action colocated with the object doesn't pin it, though: if
        // the object migrates while such an action runs, this tracks the
        // call on the object's new locality instead of the one the action
        // runs on (see #8815).
        try
        {
            return resolver(object_) == locality_id;
        }
        catch (...)
        {
            // the object can't be found, leave the call alone
            return false;
        }
    }

    void outstanding_call::complete_abandoned_call(
        outstanding_call* call, std::exception_ptr const& e)
    {
        auto complete = [call, e]() {
            call->complete_abandoned(e);
            call->release_call_reference();
        };

        // Completing a call may run continuations inline, which may wait for
        // another one of these calls: none of them may hold up the others, or
        // the caller.
        hpx::detail::try_catch_exception_ptr([&] { hpx::post(complete); },
            [&](std::exception_ptr const&) {
                // no thread could be created (not in a catch block, as this
                // may suspend)
                complete();
            });
    }

    void outstanding_call::abandon_object_call(outstanding_call* call,
        std::uint32_t const locality_id, std::exception_ptr const& e)
    {
        // The reference held by the list goes with the call once it is
        // claimed here. Asking for the object first gives the news that the
        // call was forwarded some time to arrive.
        bool const lives_there = call->object_lives_on(locality_id);
        if (call->claim_abandoned(locality_id, lives_there))
        {
            complete_abandoned_call(call, e);
        }
        call->release_call_reference();
    }

    void abandon_outstanding_calls(std::uint32_t const locality_id)
    {
        // The calls to objects that can migrate (see track_object) are not
        // bound to a locality, the locality their objects live on has to be
        // looked up first. Collect them before the calls to the lost
        // locality are completed below; each of them is kept alive by a
        // reference of its own until it has been looked at.
        std::vector<outstanding_call*> object_calls;
        hpx::detail::try_catch_exception_ptr(
            [&] {
                call_lists::for_each_entry([&](auto& list) {
                    std::lock_guard<hpx::spinlock> l(list.mtx);
                    for (outstanding_call* call = list.data; call != nullptr;
                        call = call->next_)
                    {
                        if (call->object_)
                        {
                            // the reference is taken only once the call is
                            // listed, so that a failed push_back leaves none
                            object_calls.push_back(call);
                            call->add_call_reference();
                        }
                    }
                });
            },
            [&](std::exception_ptr const& ep) {
                // Listing the calls needs memory, which may run out: the
                // references taken so far are released (the calls stay in
                // their lists), the calls bound to the lost locality are
                // completed still, and the failure is reported. The calls to
                // objects that can migrate are left to complete as usual
                // then.
                for (outstanding_call* const call : object_calls)
                {
                    call->release_call_reference();
                }
                outstanding_call::abandon(
                    [locality_id](outstanding_call const* call) {
                        return call->locality_id_ == locality_id;
                    },
                    &make_abandoned_exception);
                std::rethrow_exception(ep);
            });

        // The calls bound to the lost locality are completed right away.
        outstanding_call::abandon(
            [locality_id](outstanding_call const* call) {
                return !call->object_ && call->locality_id_ == locality_id;
            },
            &make_abandoned_exception);

        if (object_calls.empty())
        {
            return;
        }

        // The collected calls hold references that have to be released either
        // way.
        std::exception_ptr const e =
            make_exception_or_failure(&make_abandoned_exception, locality_id);

        // Looking up where an object lives may take a while (it waits for a
        // migration to end), each call is looked at by a thread of its own.
        for (outstanding_call* const call : object_calls)
        {
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    hpx::post([call, locality_id, e]() {
                        outstanding_call::abandon_object_call(
                            call, locality_id, e);
                    });
                },
                [&](std::exception_ptr const&) {
                    // No thread could be created, look at the call right here
                    // instead (the lookup may make this wait, which it mustn't
                    // in a catch block). If the object lives on the lost
                    // locality, no result can arrive anymore, the call has to
                    // be completed. This releases the reference.
                    outstanding_call::abandon_object_call(call, locality_id, e);
                });
        }
    }

    void call_was_sent(naming::gid_type const& reply_id,
        naming::gid_type const& object, std::uint32_t const locality_id)
    {
        naming::gid_type const reply =
            naming::detail::get_stripped_gid(reply_id);
        naming::gid_type const id = naming::detail::get_stripped_gid(object);

        auto& list = call_lists::entry_for(outstanding_call::list_key(reply));
        std::lock_guard<hpx::spinlock> l(list.mtx);
        for (outstanding_call* call = list.data; call != nullptr;
            call = call->next_)
        {
            if (call->reply_id_ == reply && call->object_ &&
                naming::detail::get_stripped_gid(call->object_) == id)
            {
                call->locality_id_ = locality_id;
                return;
            }
        }
    }

    void abandon_all_outstanding_calls()
    {
        // Set the flag first: a call tracked concurrently is either found
        // below or abandons itself (see link()). This includes the calls to
        // objects that can migrate: no reply can arrive from anywhere.
        abandon_new_calls.store(true, std::memory_order_seq_cst);

        outstanding_call::abandon(
            [](outstanding_call const*) { return true; }, &make_left_exception);
    }

    bool finish_calls_to_leaving_locality(std::uint32_t const locality_id,
        std::chrono::steady_clock::duration const timeout)
    {
        auto& leaving = get_leaving_localities();
        {
            std::lock_guard<hpx::spinlock> l(leaving.mtx);
            leaving.ids.insert(locality_id);
            leaving.any.store(true, std::memory_order_seq_cst);
        }

        // It may have left already, if this was held up: nothing would forget
        // it anymore then.
        if (parcelset::locality_was_disconnected(locality_id))
        {
            leaving_locality_gone(locality_id);
        }

        auto const any_open = [locality_id] {
            bool found = false;
            call_lists::for_each_entry([&](auto& list) {
                std::lock_guard<hpx::spinlock> l(list.mtx);
                for (outstanding_call const* call = list.data;
                    !found && call != nullptr; call = call->next_)
                {
                    found = !call->object_ && call->locality_id_ == locality_id;
                }
            });
            return found;
        };

        // Usually there is no open call, or its reply arrives at once: ask
        // again soon first, then less and less often.
        auto const deadline = std::chrono::steady_clock::now() + timeout;
        std::chrono::microseconds pause(50);
        while (any_open())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            hpx::this_thread::sleep_for(pause);
            pause = (std::min) (2 * pause, std::chrono::microseconds(10000));
        }
        return true;
    }

    void leaving_locality_gone(std::uint32_t const locality_id)
    {
        auto& leaving = get_leaving_localities();
        std::lock_guard<hpx::spinlock> l(leaving.mtx);
        leaving.ids.erase(locality_id);
        if (leaving.ids.empty())
        {
            // Publishes nothing: calls find the locality recorded as
            // disconnected when they are sent.
            leaving.any.store(false, std::memory_order_relaxed);
        }
    }

    void resume_outstanding_calls() noexcept
    {
        // Publishes nothing: it only stops abandoning calls tracked later.
        abandon_new_calls.store(false, std::memory_order_relaxed);

        // The ids of localities that left the runtime before this one may be
        // used again.
        auto& leaving = get_leaving_localities();
        std::lock_guard<hpx::spinlock> l(leaving.mtx);
        leaving.ids.clear();
        leaving.any.store(false, std::memory_order_relaxed);
    }

    namespace {

        // The localities that were lost and the functions to invoke for
        // them. Locality ids are not reused, the set grows by one entry per
        // lost locality (a fenced locality that joins again in a new epoch is
        // removed, see locality_rejoined).
        struct lost_localities
        {
            hpx::spinlock mtx;
            std::unordered_set<std::uint32_t> ids;

            // the latest epoch each fenced locality has joined again in (one
            // entry per locality that has joined again after a fence), see
            // locality_lost
            std::unordered_map<std::uint32_t, std::uint64_t> rejoined_epochs;

            std::vector<void (*)(std::uint32_t)> handlers;
        };

        lost_localities& get_lost_localities()
        {
            static lost_localities lost;
            return lost;
        }

        // Records the loss and handles it, see locality_lost. The epoch of a
        // fence is given, none for a final loss.
        bool record_locality_lost(std::uint32_t const locality_id,
            std::optional<std::uint64_t> const epoch)
        {
            std::vector<void (*)(std::uint32_t)> handlers;
            {
                auto& lost = get_lost_localities();
                std::lock_guard<hpx::spinlock> l(lost.mtx);
                if (epoch)
                {
                    // a later epoch has started since the one fenced
                    auto const it = lost.rejoined_epochs.find(locality_id);
                    if (it != lost.rejoined_epochs.end() && it->second > *epoch)
                    {
                        return false;
                    }
                }
                lost.ids.insert(locality_id);
                handlers = lost.handlers;
            }

            // the handlers are invoked without holding the lock, they may wait
            for (auto const handler : handlers)
            {
                handler(locality_id);
            }

            abandon_outstanding_calls(locality_id);
            return true;
        }
    }    // namespace

    void locality_lost(std::uint32_t const locality_id)
    {
        record_locality_lost(locality_id, std::nullopt);
    }

    bool locality_lost(
        std::uint32_t const locality_id, std::uint64_t const epoch)
    {
        return record_locality_lost(locality_id, epoch);
    }

    void add_locality_lost_handler(void (*handler)(std::uint32_t))
    {
        auto& lost = get_lost_localities();
        std::lock_guard<hpx::spinlock> l(lost.mtx);
        lost.handlers.push_back(handler);
    }

    bool was_locality_lost(std::uint32_t const locality_id)
    {
        auto& lost = get_lost_localities();
        std::lock_guard<hpx::spinlock> l(lost.mtx);
        return lost.ids.contains(locality_id);
    }

    namespace {

        // the functions to invoke for a suspected locality, see
        // locality_suspected
        struct suspicion_handlers
        {
            hpx::spinlock mtx;
            std::vector<void (*)(std::uint32_t)> handlers;
        };

        suspicion_handlers& get_suspicion_handlers()
        {
            static suspicion_handlers suspicion;
            return suspicion;
        }
    }    // namespace

    void locality_suspected(std::uint32_t const locality_id)
    {
        std::vector<void (*)(std::uint32_t)> handlers;
        {
            auto& suspicion = get_suspicion_handlers();
            std::lock_guard<hpx::spinlock> l(suspicion.mtx);
            handlers = suspicion.handlers;
        }

        // invoked without holding the lock, as for locality_lost
        for (auto const handler : handlers)
        {
            handler(locality_id);
        }
    }

    void add_locality_suspected_handler(void (*handler)(std::uint32_t))
    {
        auto& suspicion = get_suspicion_handlers();
        std::lock_guard<hpx::spinlock> l(suspicion.mtx);
        suspicion.handlers.push_back(handler);
    }

    void locality_rejoined(
        std::uint32_t const locality_id, std::uint64_t const epoch)
    {
        // Only the record goes: the handlers have ended what the old epoch
        // had started, and the calls abandoned then were made to it. The new
        // epoch starts with nothing outstanding. The epoch is remembered, so
        // that a loss of an earlier epoch can't bring the record back.
        auto& lost = get_lost_localities();
        std::lock_guard<hpx::spinlock> l(lost.mtx);
        lost.ids.erase(locality_id);
        auto& latest = lost.rejoined_epochs[locality_id];
        if (latest < epoch)
        {
            latest = epoch;
        }
    }
}    // namespace hpx::parcelset::detail

#endif
