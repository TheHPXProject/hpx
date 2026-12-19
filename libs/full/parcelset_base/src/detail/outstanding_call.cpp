//  Copyright (c) 2026 The STE||AR-Group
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

#include <hpx/parcelset_base/detail/outstanding_call.hpp>

#include <atomic>
#include <cstdint>
#include <exception>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace hpx::parcelset::detail {

    namespace {

        // The calls are spread over several lists, as every remote call is
        // added to and removed from one. The address of a call selects its
        // list, the data of an entry is the first call of the list.
        using call_lists = hpx::spinlock_pool<outstanding_call,
            HPX_HAVE_SPINLOCK_POOL_NUM, outstanding_call*>;
    }    // namespace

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

    void outstanding_call::link() noexcept
    {
        tracked_ = true;
        add_call_reference();

        auto& list = call_lists::entry_for(this);
        std::lock_guard<hpx::spinlock> l(list.mtx);
        next_ = list.data;
        if (next_ != nullptr)
        {
            next_->prev_ = this;
        }
        list.data = this;
        linked_ = true;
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
            unlink(list.data);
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

        // An object can't migrate while a call is executed on it, the call
        // is executed (or its result is sent) where the object lives. The
        // lookup waits for a migration of the object to end.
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
        try
        {
            hpx::post(complete);
        }
        catch (...)
        {
            // no thread could be created
            complete();
        }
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

    void abandon_outstanding_calls(std::uint32_t const locality_id)
    {
        // Move the calls to a list of their own (linked through next_), as
        // completing them may run arbitrary code. The references held by the
        // lists go with them. The calls to objects stay where they are, the
        // locality their objects live on has to be looked up first (they are
        // kept alive by references of their own).
        outstanding_call* abandoned = nullptr;
        std::vector<outstanding_call*> object_calls;
        call_lists::for_each_entry([&](auto& list) {
            std::lock_guard<hpx::spinlock> l(list.mtx);
            for (outstanding_call* call = list.data; call != nullptr; /**/)
            {
                outstanding_call* const next = call->next_;
                if (call->locality_id_ == locality_id)
                {
                    call->unlink(list.data);
                    call->abandoned_ = true;
                    call->next_ = abandoned;
                    abandoned = call;
                }
                else if (call->object_)
                {
                    call->add_call_reference();
                    object_calls.push_back(call);
                }
                call = next;
            }
        });

        if (abandoned == nullptr && object_calls.empty())
        {
            return;
        }

        std::exception_ptr const e = HPX_GET_EXCEPTION(
            hpx::error::locality_was_disconnected, "abandon_outstanding_calls",
            hpx::util::format("locality {} was disconnected or stopped "
                              "responding before the result of a call to it "
                              "arrived",
                locality_id));

        while (abandoned != nullptr)
        {
            outstanding_call* const call = abandoned;
            abandoned = call->next_;
            call->next_ = nullptr;

            outstanding_call::complete_abandoned_call(call, e);
        }

        // Looking up where an object lives may take a while (it waits for a
        // migration to end), each call is looked at by a thread of its own.
        for (outstanding_call* const call : object_calls)
        {
            try
            {
                hpx::post([call, locality_id, e]() {
                    outstanding_call::abandon_object_call(call, locality_id, e);
                });
            }
            catch (...)
            {
                // No thread could be created, look at the call right here
                // instead (the lookup may make this wait). If the object
                // lives on the lost locality, no result can arrive anymore,
                // the call has to be completed. This releases the reference.
                outstanding_call::abandon_object_call(call, locality_id, e);
            }
        }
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
            std::vector<void (*)(std::uint32_t)> handlers;
        };

        lost_localities& get_lost_localities()
        {
            static lost_localities lost;
            return lost;
        }
    }    // namespace

    void locality_lost(std::uint32_t const locality_id)
    {
        std::vector<void (*)(std::uint32_t)> handlers;
        {
            auto& lost = get_lost_localities();
            std::lock_guard<hpx::spinlock> l(lost.mtx);
            lost.ids.insert(locality_id);
            handlers = lost.handlers;
        }

        // the handlers are invoked without holding the lock, they may wait
        for (auto const handler : handlers)
        {
            handler(locality_id);
        }

        abandon_outstanding_calls(locality_id);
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

    void locality_rejoined(std::uint32_t const locality_id)
    {
        // Only the record goes: the handlers have ended what the old epoch
        // had started, and the calls abandoned then were made to it. The new
        // epoch starts with nothing outstanding.
        auto& lost = get_lost_localities();
        std::lock_guard<hpx::spinlock> l(lost.mtx);
        lost.ids.erase(locality_id);
    }
}    // namespace hpx::parcelset::detail

#endif
