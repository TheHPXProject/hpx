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
#include <hpx/modules/threading_base.hpp>

#include <hpx/parcelset_base/detail/outstanding_call.hpp>
#include <hpx/parcelset_base/locality_lost_error.hpp>

#include <atomic>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hpx::parcelset::detail {

    namespace {

        struct peer_lifecycle
        {
            std::uint64_t epoch = 0;
            bool lost = false;
            bool disconnected = false;
            std::uint64_t incarnation = 0;
        };

        using peer_lifecycles =
            std::unordered_map<std::uint32_t, peer_lifecycle>;

        std::uint64_t incarnation_of(
            std::shared_ptr<peer_lifecycles const> const& peers,
            std::uint32_t locality_id)
        {
            if (peers)
            {
                auto const it = peers->find(locality_id);
                if (it != peers->end())
                    return it->second.incarnation;
            }
            return 0;
        }

        struct call_list
        {
            outstanding_call* head = nullptr;
            std::shared_ptr<peer_lifecycles const> peers;
            std::uint64_t generation = 1;
        };

        // The calls are spread over several lists, as every remote call is
        // added to and removed from one. The address of a call selects its
        // list, the data of an entry is the first call of the list.
        using call_lists = hpx::spinlock_pool<outstanding_call,
            HPX_HAVE_SPINLOCK_POOL_NUM, call_list>;

        // Set by abandon_all_outstanding_calls(): this locality left the
        // others, no reply can arrive anymore, so every call tracked from then
        // on is abandoned right away as well. Sequentially consistent, see
        // outstanding_call::track().
        std::atomic<bool> abandon_new_calls{false};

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
    }    // namespace

    namespace {
        hpx::spinlock probes_mtx;
        scoped_peer_probe* probes = nullptr;
    }    // namespace

    scoped_peer_probe::scoped_peer_probe(std::uint32_t locality)
      : thread_(threads::get_self_ptr())
      , locality_(locality)
    {
        std::lock_guard l(probes_mtx);
        next_ = probes;
        probes = this;
    }

    scoped_peer_probe::~scoped_peer_probe()
    {
        std::lock_guard l(probes_mtx);
        auto** link = &probes;
        while (*link != this)
            link = &(*link)->next_;
        *link = next_;
    }

    bool scoped_peer_probe::active(std::uint32_t locality)
    {
        auto const* self = threads::get_self_ptr();
        if (self == nullptr)
            return false;
        std::lock_guard l(probes_mtx);
        for (auto* probe = probes; probe != nullptr; probe = probe->next_)
        {
            if (probe->thread_ == self && probe->locality_ == locality)
                return true;
        }
        return false;
    }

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
            for (outstanding_call* call = list.data.head; call != nullptr; /**/)
            {
                outstanding_call* const next = call->next_;
                if (pred(call))
                {
                    call->unlink(list.data.head);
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

                // Creating the exception allocates, which may fail. This call
                // and the ones after it in the list are detached already,
                // nothing else would complete them: complete them with that
                // failure instead.
                try
                {
                    e = make_exception(exception_locality_id);
                }
                catch (...)
                {
                    e = std::current_exception();
                }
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

    void outstanding_call::track(std::uint32_t const locality_id)
    {
        HPX_ASSERT(!tracked_);

        locality_id_ = locality_id;
        link();
    }

    void outstanding_call::track_object(naming::gid_type const& object)
    {
        HPX_ASSERT(!tracked_);

        // The call is not related to a locality directly. The credits of the
        // id are not needed, its internal bits are (they tell AGAS that the
        // object can be migrated).
        locality_id_ = naming::invalid_locality_id;
        object_ = object;
        naming::detail::strip_credits_from_gid(object_);
        link();
    }

    void outstanding_call::link()
    {
        tracked_ = true;
        add_call_reference();

        auto& list = call_lists::entry_for(this);
        std::unique_lock<hpx::spinlock> l(list.mtx);
        bool fenced = false;
        if (object_)
            registration_epoch_ = list.data.generation;
        else if (list.data.peers)
        {
            auto const it = list.data.peers->find(locality_id_);
            if (it != list.data.peers->end())
            {
                registration_epoch_ = it->second.epoch;
                registration_incarnation_ = it->second.incarnation;
                fenced = it->second.lost;
                if (fenced && !it->second.disconnected &&
                    registration_epoch_ !=
                        (std::numeric_limits<std::uint64_t>::max)() &&
                    scoped_peer_probe::active(locality_id_))
                {
                    ++registration_epoch_;
                    fenced = false;
                }
            }
        }
        next_ = list.data.head;
        if (next_ != nullptr)
        {
            next_->prev_ = this;
        }
        list.data.head = this;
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
        else if (fenced)
        {
            abandon(
                [this](outstanding_call const* call) { return call == this; },
                &make_abandoned_exception);
        }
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
            auto& list = call_lists::entry_for(this);
            std::lock_guard<hpx::spinlock> l(list.mtx);
            if (!linked_)
            {
                return false;
            }
            unlink(list.data.head);
        }

        // the caller holds a reference of its own
        release_call_reference();
        return true;
    }

    bool outstanding_call::claim_abandoned() noexcept
    {
        auto& list = call_lists::entry_for(this);
        std::lock_guard<hpx::spinlock> l(list.mtx);
        if (!linked_)
        {
            return false;
        }
        unlink(list.data.head);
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
        // claimed here.
        if (call->object_lives_on(locality_id) && call->claim_abandoned())
        {
            complete_abandoned_call(call, e);
        }
        call->release_call_reference();
    }

    struct outstanding_call_fence
    {
        static void abandon(std::uint32_t locality_id, std::uint64_t epoch,
            std::uint64_t object_generation,
            std::optional<std::uint64_t> incarnation = {}, bool stale = false);
    };

    void outstanding_call_fence::abandon(std::uint32_t const locality_id,
        std::uint64_t const epoch, std::uint64_t const object_generation,
        std::optional<std::uint64_t> const incarnation, bool const stale)
    {
        // A delayed fence can finish calls registered in its own incarnation.
        // A current fence also finishes calls that survived a shadow reset.
        auto const matches = [=](outstanding_call const* call) {
            if (call->locality_id_ != locality_id)
                return false;
            if (incarnation && call->registration_incarnation_ != *incarnation)
                return !stale && call->registration_incarnation_ < *incarnation;
            return call->registration_epoch_ <= epoch;
        };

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
                    for (outstanding_call* call = list.data.head;
                        call != nullptr; call = call->next_)
                    {
                        if (call->object_ &&
                            call->registration_epoch_ <= object_generation)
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
                outstanding_call::abandon(matches, &make_abandoned_exception);
                std::rethrow_exception(ep);
            });

        // The calls bound to the lost locality are completed right away.
        outstanding_call::abandon(matches, &make_abandoned_exception);

        if (object_calls.empty())
        {
            return;
        }

        // Creating the exception allocates, which may fail. The collected
        // calls hold references that have to be released either way: abandon
        // the ones whose object lives on the lost locality with that failure
        // instead.
        std::exception_ptr e;
        try
        {
            e = make_abandoned_exception(locality_id);
        }
        catch (...)
        {
            e = std::current_exception();
        }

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

    void abandon_outstanding_calls(std::uint32_t const locality_id)
    {
        constexpr auto all = (std::numeric_limits<std::uint64_t>::max)();
        outstanding_call_fence::abandon(locality_id, all, all);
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

    namespace {

        // The localities that were lost and the functions to invoke for
        // them. Locality ids are not reused, the set grows by one entry per
        // lost locality (a fenced locality that joins again in a new epoch is
        // removed, see locality_rejoined).
        struct lost_localities
        {
            hpx::spinlock mtx;
            std::shared_ptr<peer_lifecycles const> peers;
            std::uint64_t generation = 1;

            // Changes are rare. Publish one immutable table to each list.
            // A call reads it under its existing list lock, without a global
            // lock or an allocation on the registration path.
            void publish(std::shared_ptr<peer_lifecycles const> updated)
            {
                ++generation;
                call_lists::for_each_entry([&](auto& list) {
                    std::lock_guard<hpx::spinlock> lock(list.mtx);
                    list.data.peers = updated;
                    list.data.generation = generation;
                });
                peers = HPX_MOVE(updated);
            }

            std::shared_ptr<peer_lifecycles> copy_peers() const
            {
                return peers ? std::make_shared<peer_lifecycles>(*peers) :
                               std::make_shared<peer_lifecycles>();
            }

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
            std::optional<std::uint64_t> const epoch,
            std::optional<std::uint64_t> expected_incarnation = {})
        {
            std::vector<void (*)(std::uint32_t)> handlers;
            std::uint64_t object_generation = 0;
            std::uint64_t fence_epoch = epoch.value_or(0);
            bool stale = false;
            {
                auto& lost = get_lost_localities();
                std::lock_guard<hpx::spinlock> l(lost.mtx);
                auto const incarnation =
                    incarnation_of(lost.peers, locality_id);
                stale = expected_incarnation &&
                    *expected_incarnation != incarnation;
                if (!expected_incarnation)
                    expected_incarnation = incarnation;
                if (!stale && epoch && lost.peers)
                {
                    auto const it = lost.peers->find(locality_id);
                    stale =
                        it != lost.peers->end() && it->second.epoch > *epoch;
                }
                if (!stale)
                {
                    handlers = lost.handlers;
                    auto updated = lost.copy_peers();
                    auto& peer = (*updated)[locality_id];
                    if (epoch)
                        peer.epoch = *epoch;
                    peer.lost = true;
                    peer.disconnected |= !epoch;
                    fence_epoch = peer.disconnected ?
                        (std::numeric_limits<std::uint64_t>::max)() :
                        peer.epoch;
                    object_generation = lost.generation;
                    lost.publish(HPX_MOVE(updated));
                }
            }

            // A delayed fence can still finish calls bound to its epoch.
            // It cannot declare the current incarnation lost or infer the
            // old destination of a migratable object.
            if (stale)
            {
                outstanding_call_fence::abandon(
                    locality_id, *epoch, 0, expected_incarnation, true);
                return false;
            }

            // the handlers are invoked without holding the lock, they may wait
            for (auto const handler : handlers)
            {
                handler(locality_id);
            }

            // Include object calls made by the handlers while this peer was
            // still lost. A rejoin in the meantime protects later calls.
            {
                auto& lost = get_lost_localities();
                std::lock_guard l(lost.mtx);
                if (lost.peers)
                {
                    auto const peer = lost.peers->find(locality_id);
                    if (peer != lost.peers->end() && peer->second.lost &&
                        peer->second.incarnation == *expected_incarnation &&
                        (!epoch || peer->second.epoch == *epoch))
                        object_generation = lost.generation;
                }
            }

            outstanding_call_fence::abandon(locality_id, fence_epoch,
                object_generation, expected_incarnation);
            return true;
        }
    }    // namespace

    void resume_outstanding_calls() noexcept
    {
        // A new runtime can reuse the locality ids of the previous run.
        auto& lost = get_lost_localities();
        std::lock_guard<hpx::spinlock> lock(lost.mtx);
        if (lost.peers)
            lost.publish({});
        abandon_new_calls.store(false, std::memory_order_relaxed);
    }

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

    std::uint64_t locality_epoch_incarnation(std::uint32_t const locality_id)
    {
        auto& lost = get_lost_localities();
        std::lock_guard lock(lost.mtx);
        return incarnation_of(lost.peers, locality_id);
    }

    bool locality_lost(std::uint32_t const locality_id,
        std::uint64_t const epoch, std::uint64_t const incarnation)
    {
        return record_locality_lost(locality_id, epoch, incarnation);
    }

    bool was_locality_lost(std::uint32_t const locality_id)
    {
        auto& lost = get_lost_localities();
        std::lock_guard<hpx::spinlock> l(lost.mtx);
        if (!lost.peers)
            return false;
        auto const peer = lost.peers->find(locality_id);
        return peer != lost.peers->end() && peer->second.lost;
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
        // A removed supervision record may restart at epoch zero even if
        // the peer was never lost. Its pending calls must follow that reset.
        auto& lost = get_lost_localities();
        std::lock_guard<hpx::spinlock> l(lost.mtx);
        auto updated = lost.copy_peers();
        auto& peer = (*updated)[locality_id];
        // A newly opened shadow may also reuse exactly the old epoch.
        bool const reset = epoch <= peer.epoch;
        peer = {epoch, false, false, peer.incarnation + (reset ? 1u : 0u)};
        lost.publish(HPX_MOVE(updated));
    }
}    // namespace hpx::parcelset::detail

#endif
