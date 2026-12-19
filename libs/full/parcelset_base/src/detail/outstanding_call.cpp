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

#include <hpx/parcelset_base/detail/outstanding_call.hpp>

#include <atomic>
#include <cstdint>
#include <exception>
#include <mutex>

namespace hpx::parcelset::detail {

    namespace {

        // The calls are spread over several lists, as every remote call is
        // added to and removed from one. The address of a call selects its
        // list, the data of an entry is the first call of the list.
        using call_lists = hpx::spinlock_pool<outstanding_call,
            HPX_HAVE_SPINLOCK_POOL_NUM, outstanding_call*>;

        // Set by abandon_all_outstanding_calls(): this locality left the
        // others, no reply can arrive anymore, so every call tracked from then
        // on is abandoned right away as well. Sequentially consistent, see
        // outstanding_call::track().
        std::atomic<bool> abandon_new_calls{false};

        std::exception_ptr make_abandoned_exception(
            std::uint32_t const locality_id)
        {
            return HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
                "abandon_outstanding_calls",
                hpx::util::format("locality {} was disconnected or stopped "
                                  "responding before the result of a call to "
                                  "it arrived",
                    locality_id));
        }

        std::exception_ptr make_left_exception(std::uint32_t const locality_id)
        {
            return HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
                "abandon_all_outstanding_calls",
                hpx::util::format("this locality was disconnected from all "
                                  "others before the result of a call to "
                                  "locality {} arrived",
                    locality_id));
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
        tracked_ = true;
        add_call_reference();

        auto& list = call_lists::entry_for(this);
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

    void abandon_outstanding_calls(std::uint32_t const locality_id)
    {
        outstanding_call::abandon(
            [locality_id](outstanding_call const* call) {
                return call->locality_id_ == locality_id;
            },
            &make_abandoned_exception);
    }

    void abandon_all_outstanding_calls()
    {
        // Set the flag first: a call tracked concurrently is either found
        // below or abandons itself (see track()).
        abandon_new_calls.store(true, std::memory_order_seq_cst);

        outstanding_call::abandon(
            [](outstanding_call const*) { return true; }, &make_left_exception);
    }

    void resume_outstanding_calls() noexcept
    {
        // Publishes nothing: it only stops abandoning calls tracked later.
        abandon_new_calls.store(false, std::memory_order_relaxed);
    }
}    // namespace hpx::parcelset::detail

#endif
