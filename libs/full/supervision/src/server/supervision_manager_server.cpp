//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/lock_registration.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>

#include <hpx/supervision/server/activity_agent.hpp>
#include <hpx/supervision/server/agent.hpp>
#include <hpx/supervision/server/supervision_manager.hpp>
#include <hpx/supervision/supervision_api.hpp>
#include <hpx/supervision/supervision_manager.hpp>
#include <hpx/supervision/testing.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

    // Testing infrastructure support
    hpx::spinlock register_observer_hook_mtx;
    std::function<void()> register_observer_snapshot_hook;

    std::function<void()> get_register_observer_snapshot_hook()
    {
        std::lock_guard<hpx::spinlock> l(register_observer_hook_mtx);
        return register_observer_snapshot_hook;
    }

    // Completes await_terminal() waiters on a new thread. This may run
    // continuations inline, which may block: that must not hold up the thread
    // that publishes an event.
    template <typename F>
    void complete_waiters(F&& f)
    {
        // Shared, as f holds promises and is still needed if post() fails.
        // The waiters must be completed whatever fails here: the caller may
        // have counted them as in flight (see callbacks_in_flight_), and
        // takes them off only once they are complete.
        std::shared_ptr<std::decay_t<F>> complete;
        try
        {
            complete = std::make_shared<std::decay_t<F>>(HPX_FORWARD(F, f));
        }
        catch (...)
        {
            // No memory for it: complete them here. make_shared allocates
            // before it moves f there, so f is still whole.
            f();
            return;
        }

        try
        {
            hpx::post([complete]() { (*complete)(); });
        }
        catch (...)
        {
            // no thread could be created
            (*complete)();
        }
    }

    // The given timeout as a duration of the steady clock, saturated at its
    // largest value: the timeout may be any positive number of milliseconds,
    // more than that duration can hold if it counts nanoseconds.
    std::chrono::steady_clock::duration to_steady_duration(
        std::chrono::milliseconds const timeout) noexcept
    {
        constexpr auto largest =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                (std::chrono::steady_clock::duration::max) ());
        return timeout >= largest ?
            (std::chrono::steady_clock::duration::max) () :
            std::chrono::steady_clock::duration(timeout);
    }

    // Completes a single await_terminal() waiter on a thread of its own.
    // Setting its promise runs the continuations attached to its future
    // inline, and those may block, for instance until a call returns that
    // completes only once the target is fenced. Completing all waiters one
    // after the other on the same thread would hold up the remaining ones,
    // among them the failure detector's own grace window waits for the same
    // target, and with them the fencing the blocked continuation waits for.
    template <typename Promise, typename F>
    void complete_waiter(Promise& promise, F&& f)
    {
        complete_waiters([promise = HPX_MOVE(promise),
                             f = HPX_FORWARD(F, f)]() mutable { f(promise); });
    }
}    // namespace

namespace hpx::supervision::testing {

    void set_register_observer_snapshot_hook(std::function<void()> hook)
    {
        std::lock_guard<hpx::spinlock> l(register_observer_hook_mtx);
        register_observer_snapshot_hook = HPX_MOVE(hook);
    }
}    // namespace hpx::supervision::testing

namespace hpx::supervision::server {

    namespace {

        // Whether the delivery of an event published in the background to
        // some locality (see outstanding_delivery::background) is still
        // under way.
        bool in_progress(hpx::shared_future<void> const& delivery)
        {
            return delivery.valid() && !delivery.is_ready();
        }

        // Events are published on the locality that tracks the target, and
        // only redistributed to the observers through their callbacks. A
        // delivery that fails is therefore the observer's problem, not the
        // target's: its callback threw, or its locality can't be reached.
        // The target keeps its state. An observer whose locality is lost is
        // dropped (see fire_event()), any other failure is logged here.
        void log_failed_delivery(hpx::id_type const& target,
            std::uint64_t const event_sequence_number,
            std::exception_ptr const& e)
        {
            LRT_(warning).format(
                "supervision_manager: delivering event {} of target {} to an "
                "observer failed, the target's state is kept: {}",
                event_sequence_number, target, hpx::get_error_what(e));
        }

        // Whether e, the failure of a call this locality made to agent, says
        // that agent's locality is lost: sending to it failed, or it was
        // disconnected. A remote observer's callback runs on the observer's
        // locality, so an exception it throws carries that locality's id,
        // even if it is locality_was_disconnected (say, from a remote call
        // the callback made itself). Only a failure raised here can come from
        // sending to the observer. A local observer cannot become
        // unreachable.
        bool is_observer_locality_lost(
            hpx::id_type const& agent, std::exception_ptr const& e)
        {
            std::uint32_t const here = agas::get_locality_id();
            std::uint32_t const agent_locality =
                naming::get_locality_id_from_gid(agent.get_gid());
            if (agent_locality == here)
            {
                return false;
            }

            return (parcelset::is_locality_lost_error(e) &&
                       hpx::get_error_locality_id(e) == here) ||
                parcelset::locality_was_disconnected(agent_locality);
        }

        // How often the locality of an observer is probed while an event
        // waits for the notification of the current state to it, see
        // supervision_manager::wait_for_initial_notification().
        constexpr std::chrono::seconds initial_notification_probe_interval{1};

        // The most probes of one wait that may be outstanding: one that is
        // never answered stays a pending call, so no more are sent then.
        constexpr std::size_t max_unanswered_probes = 4;

        // Sends a request that needs no observer and is answered right away
        // to the supervision manager on the given locality. Fails with
        // locality_was_disconnected (raised here) if it can't be sent there.
        hpx::future<lifecycle_state> probe_locality(
            std::uint32_t const locality, hpx::id_type const& target)
        {
            return hpx::detail::try_catch_exception_ptr(
                [&]() {
                    using action_type = supervision_manager::query_state_action;
                    hpx::id_type const dest(
                        hpx::supervision::supervision_manager::
                            get_service_instance(locality),
                        hpx::id_type::management_type::unmanaged);
                    return hpx::async(action_type(), dest, target);
                },
                [&](std::exception_ptr const& e) {
                    return hpx::make_exceptional_future<lifecycle_state>(e);
                });
        }
    }    // namespace

    supervision_manager::supervision_manager()
      : base_type(supervision::detail::supervision_manager_msb,
            supervision::detail::supervision_manager_lsb)
    {
    }

    supervision_manager::~supervision_manager()
    {
        // Cancel the sweep timer first. This alone is not sufficient to make
        // teardown safe, though: sweep_timer_callback() captures a raw
        // `this` and runs asynchronously on a thread pool, and
        // pool_timer::stop() only cancels a not-yet-fired wait, it does not
        // wait for an already-dispatched callback invocation to finish. So
        // also set shutting_down_ (checked by sweep_timer_callback() under
        // mtx_ before it touches anything else) and wait for
        // callbacks_in_flight_ to drain to zero, guaranteeing no invocation
        // is still running before any other member (in particular mtx_ and
        // waiters_) starts being destroyed.
        {
            std::lock_guard<hpx::spinlock> timer_l(sweep_timer_mtx_);
            if (sweep_timer_.is_valid())
            {
                [[maybe_unused]] bool const result = sweep_timer_.stop();
            }
        }

        std::unique_lock<hpx::spinlock> l(mtx_);
        shutting_down_ = true;

        while (callbacks_in_flight_ > 0)
        {
            shutdown_cv_.wait(l);
        }
    }

    // Drains any await_terminal() waiters registered for this exact (target,
    // epoch) pair once it has reached a terminal event; a no-op otherwise. The
    // returned promises are resolved by the caller after the lock has been
    // released.
    supervision_manager::waiters_t
    supervision_manager::drain_terminal_waiters_locked(
        std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
        std::uint64_t const epoch, event const last_event)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        waiters_t to_resolve;
        if (is_terminal(last_event))
        {
            if (auto const wit =
                    waiters_.find(waiter_key{.target = target, .epoch = epoch});
                wit != waiters_.end())
            {
                to_resolve = HPX_MOVE(wit->second);
                waiters_.erase(wit);
                recompute_earliest_deadline_locked(l);
            }
        }
        return to_resolve;
    }

    // Drains all await_terminal() waiters registered for this target at an
    // epoch below `epoch`, i.e. waiters that are now stale because the
    // target has entered a newer epoch. The caller invalidates the returned
    // promises after the lock has been released.
    supervision_manager::stale_waiters_t
    supervision_manager::drain_stale_waiters_locked(
        std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
        std::uint64_t const epoch)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        stale_waiters_t stale;

        auto const lo =
            waiters_.lower_bound(waiter_key{.target = target, .epoch = 0});
        auto const hi =
            waiters_.lower_bound(waiter_key{.target = target, .epoch = epoch});
        for (auto it = lo; it != hi; /**/)
        {
            stale.emplace_back(it->first.epoch, HPX_MOVE(it->second));
            it = waiters_.erase(it);
        }

        if (!stale.empty())
        {
            recompute_earliest_deadline_locked(l);
        }

        return stale;
    }

    // Recomputes earliest_deadline_ from scratch by folding over every
    // remaining waiter in waiters_. Called by drain_terminal_waiters_locked()
    // and drain_stale_waiters_locked(), which only touch a single target/epoch
    // bucket (or a small range of buckets) and therefore cannot otherwise tell
    // whether the waiter(s) they just erased held the current earliest
    // deadline. drain_expired_waiters_locked() does not use this helper: since
    // it already performs a full scan of waiters_, it derives the new earliest
    // deadline directly as a byproduct of that scan instead.
    void supervision_manager::recompute_earliest_deadline_locked(
        std::unique_lock<hpx::spinlock>& l)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        auto next_deadline = (std::chrono::steady_clock::time_point::max) ();
        for (auto const& val : waiters_ | std::views::values)
        {
            for (auto const& [_, deadline] : val)
            {
                next_deadline = (std::min) (next_deadline, deadline);
            }
        }
        earliest_deadline_ = next_deadline;
    }

    // Entering a new epoch resets the target's sequence number and
    // unconditionally records the event: a higher epoch starts a fresh
    // lifecycle for the target, regardless of what was last recorded for the
    // previous epoch.
    supervision_manager::apply_result
    supervision_manager::apply_new_epoch_locked(
        std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
        supervision::event const ev, std::uint64_t const epoch)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        if (!is_valid_transition(event::unknown, ev))
        {
            l.unlock();

            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "supervision_manager::apply_new_epoch_locked",
                "invalid lifecycle event transition: a new epoch must begin "
                "with a started event");
        }

        lifecycle_state const state = {.actor = target,
            .last_event = ev,
            .timestamp = std::chrono::steady_clock::now(),
            .event_sequence_number = 1,
            .epoch = epoch};
        states_[target] = state;

        auto to_resolve =
            drain_terminal_waiters_locked(l, target, epoch, state.last_event);

        lifecycle_event_notification notification = {.actor = target,
            .event = state.last_event,
            .event_time = state.timestamp,
            .event_sequence_number = state.event_sequence_number,
            .epoch = state.epoch,
            .ec = state.ec};

        return {.notification = HPX_MOVE(notification),
            .to_resolve = HPX_MOVE(to_resolve)};
    }

    // Applies an event within the target's current epoch, subject to the
    // terminal-state latch and lifecycle transition validation. Returns
    // std::nullopt when a duplicate terminal event is absorbed (the caller
    // translates this to publish_result::already_terminal); throws (after
    // unlocking `l`) on an invalid transition or a failed insert.
    std::optional<supervision_manager::apply_result>
    supervision_manager::apply_current_epoch_locked(
        std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
        event const ev, std::uint64_t const epoch)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        auto const it = states_.find(target);
        event const prev_event =
            it != states_.end() ? it->second.last_event : event::unknown;

        // A terminal event (completed/failed) was reached, absorb any further
        // event without mutating state or notifying observers again.
        if (is_terminal(prev_event) && is_terminal(ev))
        {
            // exactly-once completion: the target already reached a terminal
            // event, ignore this (duplicate) publication
            return std::nullopt;
        }

        if (!is_valid_transition(prev_event, ev))
        {
            l.unlock();

            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "supervision_manager::apply_current_epoch_locked",
                "invalid lifecycle event transition");
        }

        lifecycle_state state = {.actor = target,
            .last_event = ev,
            .timestamp = std::chrono::steady_clock::now(),
            .event_sequence_number = 1,
            .epoch = epoch};

        if (it != states_.end())
        {
            state.event_sequence_number = it->second.event_sequence_number + 1;
            it->second = state;
        }
        else
        {
            auto const [_, inserted] =
                states_.insert(std::make_pair(target, state));
            if (!inserted)
            {
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::no_success,
                    "supervision_manager::apply_current_epoch_locked",
                    "failed to insert event");
            }
        }

        auto to_resolve =
            drain_terminal_waiters_locked(l, target, epoch, state.last_event);

        lifecycle_event_notification notification = {.actor = target,
            .event = state.last_event,
            .event_time = state.timestamp,
            .event_sequence_number = state.event_sequence_number,
            .epoch = state.epoch,
            .ec = state.ec};

        return apply_result{HPX_MOVE(notification), HPX_MOVE(to_resolve)};
    }

    // Walks the entire waiters_ map and drains any waiter whose deadline is
    // at or before `now`, regardless of target/epoch: unlike
    // drain_stale_waiters_locked(), this is not scoped to a single target,
    // since the expiry sweep runs opportunistically and independently of
    // any particular publish_event()/await_terminal() call. The caller
    // invalidates the returned waiters after the lock has been released.
    supervision_manager::expired_waiters_t
    supervision_manager::drain_expired_waiters_locked(
        std::unique_lock<hpx::spinlock>& l,
        std::chrono::steady_clock::time_point const now)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        expired_waiters_t expired;
        auto next_deadline = (std::chrono::steady_clock::time_point::max) ();

        for (auto it = waiters_.begin(); it != waiters_.end(); /**/)
        {
            auto& entries = it->second;
            for (auto eit = entries.begin(); eit != entries.end(); /**/)
            {
                if (eit->deadline <= now)
                {
                    expired.push_back(expired_waiter{.target = it->first.target,
                        .epoch = it->first.epoch,
                        .promise = HPX_MOVE(eit->promise)});
                    eit = entries.erase(eit);
                }
                else
                {
                    // this waiter survives the sweep; fold it into the new
                    // earliest_deadline_ as we go, instead of re-scanning
                    // waiters_ again afterward just to recompute it
                    next_deadline = (std::min) (next_deadline, eit->deadline);

                    ++eit;
                }
            }

            it = entries.empty() ? waiters_.erase(it) : std::next(it);
        }

        earliest_deadline_ = next_deadline;
        return expired;
    }

    // Invalidates any await_terminal() waiters swept by
    // drain_expired_waiters_locked(), giving each an explicit, descriptive
    // exception instead of leaving their promises to be destroyed (which would
    // set an opaque 'broken_promise' on the attached future). Must be called
    // with mtx_ not held.
    void supervision_manager::invalidate_expired_waiters(
        expired_waiters_t& expired, hpx::function<void()> const& on_completed)
    {
        // Whatever fails here, each waiter is completed and on_completed is
        // called for it: the caller may count the waiters as in flight until
        // then (see callbacks_in_flight_), and shutdown waits for them.
        for (auto& [target, epoch, promise] : expired)
        {
            std::exception_ptr exception;
            try
            {
                exception = HPX_GET_EXCEPTION(hpx::error::future_cancelled,
                    "supervision_manager::invalidate_expired_waiters",
                    hpx::util::format(
                        "await_terminal() waiter for target {} at epoch {} "
                        "was invalidated: it timed out before the target "
                        "reached a terminal event under that epoch or the "
                        "epoch was superseded",
                        target, epoch));
            }
            catch (...)
            {
                // no memory for the message: the waiter gets that error
                exception = std::current_exception();
            }

            try
            {
                complete_waiter(promise, [exception, on_completed](auto& p) {
                    p.set_exception(exception);
                    if (on_completed)
                    {
                        on_completed();
                    }
                });
            }
            catch (...)
            {
                // The completion couldn't be made (no memory for its copy of
                // on_completed): complete the waiter here. If its promise
                // was moved into the completion already, its future reports
                // a broken promise once the completion is destroyed.
                // NOLINTBEGIN(bugprone-empty-catch)
                try
                {
                    promise.set_exception(exception);
                }
                catch (...)
                {
                    // the promise was moved, see above: nothing to do
                }
                // NOLINTEND(bugprone-empty-catch)
                if (on_completed)
                {
                    on_completed();
                }
            }
        }
    }

    void supervision_manager::callback_finished()
    {
        std::unique_lock<hpx::spinlock> l(mtx_);
        if (--callbacks_in_flight_ == 0 && (shutting_down_ || waiters_closed_))
        {
            shutdown_cv_.notify_all(HPX_MOVE(l));
        }
    }

    supervision_manager::stale_waiters_t
    supervision_manager::drain_all_waiters_for_target_locked(
        std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        // waiters_ is keyed by (target, epoch); starting at epoch 0 and walking
        // forward while target matches, picks up every epoch entry for this
        // target, not just the stale ones below some cutoff.
        stale_waiters_t stale;
        auto it =
            waiters_.lower_bound(waiter_key{.target = target, .epoch = 0});
        while (it != waiters_.end() && it->first.target == target)
        {
            // Move the waiter out before erasing so its promise can be
            // resolved (with an explicit exception) after mtx_ is released.
            stale.emplace_back(it->first.epoch, HPX_MOVE(it->second));
            it = waiters_.erase(it);
        }
        if (!stale.empty())
        {
            // The removed waiters may have held the earliest pending
            // deadline; recompute it so the timer sweep doesn't fire on
            // stale state.
            recompute_earliest_deadline_locked(l);
        }
        return stale;
    }

    // Opportunistic, lazy cleanup for abandoned await_terminal() waiters:
    // called from both await_terminal() and publish_event() so that waiters
    // never reached by the exact-epoch or epoch-supersession drain paths (e.g.
    // because the caller dropped the returned future, or the target never
    // publishes another event) are swept as a fast path, ahead of the next
    // sweep_timer_ firing.
    void supervision_manager::sweep_expired_waiters()
    {
        expired_waiters_t expired;
        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            // No outstanding waiter can have expired yet: skip the full
            // waiters_ scan performed by drain_expired_waiters_locked()
            // entirely.
            auto const now = std::chrono::steady_clock::now();
            if (earliest_deadline_ > now)
            {
                return;
            }

            expired = drain_expired_waiters_locked(l, now);
        }

        if (!expired.empty())
        {
            complete_waiters([expired = HPX_MOVE(expired)]() mutable {
                invalidate_expired_waiters(expired);
            });
        }
    }

    // Arms (or re-arms) sweep_timer_ for earliest_deadline_ unless it is
    // already armed for a deadline at or before that, or waiters_ is currently
    // empty. sweep_timer_ is one-shot (see pool_timer), so every call site that
    // can move earliest_deadline_ earlier (await_terminal()) or that needs to
    // re-arm after the timer fired (sweep_timer_callback()) goes through this
    // helper to keep armed_deadline_ in sync.
    void supervision_manager::arm_sweep_timer_locked(
        std::unique_lock<hpx::spinlock>&& l)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        constexpr auto no_deadline =
            (std::chrono::steady_clock::time_point::max) ();
        if (earliest_deadline_ == no_deadline)
        {
            // no waiters left to bound
            armed_deadline_ = no_deadline;
            return;
        }

        if (earliest_deadline_ >= armed_deadline_)
        {
            // already armed for a deadline at or before earliest_deadline_
            return;
        }

        // Record the new deadline while still holding mtx_ so concurrent
        // callers observe a consistent armed_deadline_, but release mtx_
        // before actually touching sweep_timer_ below: pool_timer::init()/
        // stop()/start() can themselves block or touch runtime-global
        // bookkeeping (e.g. register_pre_shutdown_function() on the first
        // start()), which must not happen while this object's busy-wait
        // spinlock is held. sweep_timer_mtx_ serializes concurrent arm
        // attempts against sweep_timer_ itself while mtx_ is unlocked.
        armed_deadline_ = earliest_deadline_;

        l.unlock();

        std::lock_guard<hpx::spinlock> timer_l(sweep_timer_mtx_);

        // initialize timer for the first time, if needed
        if (!sweep_timer_.is_valid())
        {
            sweep_timer_.init(
                hpx::bind_front(
                    &supervision_manager::sweep_timer_callback, this),
                hpx::function<void()>(), "supervision_manager_sweep_timer");
        }
        else
        {
            [[maybe_unused]] bool const result = sweep_timer_.stop();
        }

        // re-arm timer to new earliest deadline
        auto const now = std::chrono::steady_clock::now();
        sweep_timer_.start(earliest_deadline_ > now ?
                earliest_deadline_ - now :
                std::chrono::steady_clock::duration::zero());
    }

    // Guaranteed backstop for idle targets: unlike the opportunistic sweeps in
    // await_terminal()/publish_event(), this fires on its own once armed,
    // regardless of any further locality activity, so a waiter for a target
    // that never sees another call is still swept and invalidated at or after
    // its deadline.
    bool supervision_manager::sweep_timer_callback()
    {
        expired_waiters_t expired;
        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            if (shutting_down_)
            {
                // The destructor has begun tearing this object down (and may
                // already be waiting on shutdown_cv_ for this invocation, had
                // it been counted): do not touch any other member.
                return false;
            }
            ++callbacks_in_flight_;

            // the timer just fired, so it is no longer armed
            armed_deadline_ = (std::chrono::steady_clock::time_point::max) ();

            expired = drain_expired_waiters_locked(
                l, std::chrono::steady_clock::now());

            // The drained waiters are completed on threads of their own:
            // count each until its promise is set, so that the destructor and
            // cancel_all_waiters() wait for them as they wait for this
            // callback (this object outlives them for the same reason).
            callbacks_in_flight_ += expired.size();

            // re-arm for whatever waiters remain, so a target that stays idle
            // keeps being bounded without further locality activity
            arm_sweep_timer_locked(HPX_MOVE(l));
        }

        // (the callback holds a pointer only: making an hpx::function of it
        // doesn't allocate, and so can't fail before the waiters are
        // completed)
        invalidate_expired_waiters(expired, [this] { callback_finished(); });

        callback_finished();
        return true;
    }

    // Invalidates any await_terminal() waiters that were registered for an
    // epoch that has now been superseded, giving each an explicit, descriptive
    // exception instead of leaving their promises to be destroyed (which would
    // set an opaque 'broken_promise' on the attached future). Must be called
    // with mtx_ not held.
    void supervision_manager::invalidate_stale_waiters(
        hpx::id_type const& target, std::uint64_t const epoch,
        stale_waiters_t& stale)
    {
        for (auto& [waiter_epoch, promises] : stale)
        {
            auto exception = HPX_GET_EXCEPTION(hpx::error::stale_state,
                "supervision_manager::invalidate_stale_waiters",
                hpx::util::format(
                    "await_terminal() waiter for target {} was invalidated: "
                    "epoch advanced to {} before the awaited epoch {} "
                    "reached a terminal event",
                    target, epoch, waiter_epoch));

            for (auto& [promise, _] : promises)
            {
                complete_waiter(promise,
                    [exception](auto& p) { p.set_exception(exception); });
            }
        }
    }

    // Resolves any await_terminal() waiters extracted by
    // drain_terminal_waiters_locked(). Must be called with mtx_ not held, so
    // arbitrary continuations attached to the waiters' futures don't run while
    // holding it.
    void supervision_manager::resolve_terminal_waiters(
        lifecycle_event_notification const& notification, waiters_t& to_resolve)
    {
        if (to_resolve.empty())
        {
            return;
        }

        lifecycle_state const resolved_state = {.actor = notification.actor,
            .last_event = notification.event,
            .timestamp = notification.event_time,
            .event_sequence_number = notification.event_sequence_number,
            .epoch = notification.epoch,
            .ec = notification.ec};

        for (auto& [promise, _] : to_resolve)
        {
            complete_waiter(promise,
                [resolved_state](auto& p) { p.set_value(resolved_state); });
        }
    }

    // Shared implementation of publish_event()/publish_event_no_notify(): see
    // the header for what each of the two callers does differently with the
    // returned outcome.
    supervision_manager::apply_event_outcome
    supervision_manager::apply_event_and_resolve(hpx::id_type const& target,
        event const ev, std::uint64_t const epoch, delivery_mode const mode)
    {
        sweep_expired_waiters();

        lifecycle_event_notification notification;
        waiters_t to_resolve;
        stale_waiters_t stale;

        // Captured before states_ is (possibly) mutated below: true only for a
        // target that has never had a states_ entry before this call, i.e. this
        // is its first-ever publish_event. Drives the
        // activity_transition::first_event notification fired further down;
        // unaffected by any early-return path (stale_epoch/already_terminal)
        // taken while still holding the lock, since those paths never reach
        // that code.
        bool had_state_before;

        // Snapshot of activity_observers_ taken in the very same mtx_
        // critical section as the states_/activated_at_ mutation below (see
        // deliver_activity_notification() for why): guarantees that any
        // register_activity_observer() call race is resolved consistently,
        // either its own replay already reflects this target's new state (if
        // it acquires mtx_ after this critical section) or its agent is
        // already captured here and receives the live notification below (if
        // it acquires mtx_ before this critical section) - never both, never
        // neither.
        std::vector<observer_entry> activity_observers_snapshot;

        // reserved for the first_event notification, see
        // reserve_activity_notification_locked()
        std::optional<activity_slot> slot;

        // see apply_event_outcome
        event previous_event = event::unknown;
        std::uint64_t previous_epoch = 0;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            auto const it = states_.find(target);

            had_state_before = it != states_.end();

            bool const had_target_before =
                had_state_before || observers_.contains(target);
            std::uint64_t const current_ep =
                had_state_before ? it->second.epoch : 0;

            // the state this event replaces, see apply_event_outcome
            previous_event =
                had_state_before ? it->second.last_event : event::unknown;
            previous_epoch = current_ep;

            if (!(had_state_before || had_target_before) || epoch > current_ep)
            {
                // Either target has no prior states_ entry at all - in which
                // case current_ep's default of 0 is just a bookkeeping
                // placeholder, not a claim that epoch 0 is already open, so any
                // epoch (including a legitimate first-ever epoch of 0) must
                // open a new epoch here rather than being routed into
                // apply_current_epoch_locked() below - or the caller is
                // genuinely advancing past the current epoch.
                //
                // Reject an illegal epoch opening before any waiter state is
                // touched, so a rejected 'publish' leaves waiters_ untouched.
                if (!is_valid_transition(event::unknown, ev))
                {
                    l.unlock();

                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "supervision_manager::apply_event_and_resolve",
                        "invalid lifecycle event transition: a new epoch must "
                        "begin with a started event");
                }

                stale = drain_stale_waiters_locked(l, target, epoch);

                auto&& result = apply_new_epoch_locked(l, target, ev, epoch);
                notification = HPX_MOVE(result.notification);
                to_resolve = HPX_MOVE(result.to_resolve);

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
                // A locality that failure detection has fenced is recorded as
                // lost (see parcelset::detail::locality_lost), and only
                // joining again in a new epoch salvages it. Every new epoch of
                // a locality's lifecycle, started by a local join or mirrored
                // from the locality itself, is opened here, so this is where
                // the record goes. (The state of a fenced locality stays as a
                // tombstone, also when failure detection evicts it from its
                // registry: a join continues from its epoch, so the epochs of
                // a locality only go up. It does nothing for a locality that
                // isn't recorded as lost.)
                //
                // The record is dropped while mtx_ is held: a fence in the
                // epoch opened here publishes event::failed through this lock
                // before it records the locality as lost, so it can't be
                // undone by this. A fence of an earlier epoch that records the
                // loss only afterwards is ignored, as the epoch opened here is
                // remembered with the record. The lock of the record is a leaf
                // lock (locality_lost releases it before invoking its
                // handlers).
                if (naming::is_locality(target))
                {
                    parcelset::detail::locality_rejoined(
                        naming::get_locality_id_from_id(target), epoch);
                }
#endif
            }
            else if (epoch == current_ep)
            {
                // had_state_before is guaranteed true here: the branch above
                // covers the !had_state_before case unconditionally. Re-publish
                // within an already-open epoch on a target that has a real
                // prior state.
                auto result = apply_current_epoch_locked(l, target, ev, epoch);
                if (!result)
                {
                    return {.result = publish_result::already_terminal,
                        .notification = {},
                        .had_state_before = had_state_before,
                        .activity_observers_snapshot = {},
                        .slot = {}};
                }

                notification = HPX_MOVE(result->notification);
                to_resolve = HPX_MOVE(result->to_resolve);
            }
            else    // epoch < current_ep
            {
                // stale/out-of-order publication for an epoch that has already
                // been superseded: reject without mutating state or notifying
                // observers
                return {.result = publish_result::stale_epoch,
                    .notification = {},
                    .had_state_before = had_state_before,
                    .activity_observers_snapshot = {},
                    .slot = {}};
            }

            // Record the target's original activation time for
            // register_activity_observer()'s replay logic, guarded by
            // try_emplace() so a target that was already activated via
            // register_observer() (first_observer) keeps that earlier time.
            // Only reached for a target's first-ever publish_event (see
            // had_state_before above); harmless to skip for the
            // already_terminal/stale_epoch early returns above, since neither
            // represents a new activation.
            if (!had_state_before)
            {
                activated_at_.try_emplace(target, notification.event_time);

                // See activity_observers_snapshot above: must be taken here,
                // before mtx_ is released below, not later after mtx_ has
                // already been released.
                activity_observers_snapshot = activity_observers_;

                if (mode != delivery_mode::none)
                {
                    // A heartbeat waits for nobody, not even for the
                    // activity observers. Neither does an event published
                    // in the background.
                    slot = reserve_activity_notification_locked(
                        l, target, mode != delivery_mode::wait);
                }
            }
        }

        if (!stale.empty() || !to_resolve.empty())
        {
            complete_waiters(
                [target, epoch, notification, stale = HPX_MOVE(stale),
                    to_resolve = HPX_MOVE(to_resolve)]() mutable {
                    invalidate_stale_waiters(target, epoch, stale);
                    resolve_terminal_waiters(notification, to_resolve);
                });
        }

        return {.result = publish_result::applied,
            .notification = HPX_MOVE(notification),
            .had_state_before = had_state_before,
            .activity_observers_snapshot =
                HPX_MOVE(activity_observers_snapshot),
            .previous_event = previous_event,
            .previous_epoch = previous_epoch,
            .slot = HPX_MOVE(slot)};
    }

    publish_result supervision_manager::publish_event(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch)
    {
        return publish_and_notify(target, ev, epoch, delivery_mode::wait)
            .result;
    }

    publish_result supervision_manager::publish_event_in_background(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch)
    {
        return publish_and_notify(target, ev, epoch, delivery_mode::background)
            .result;
    }

    supervision_manager::tracked_publication
    supervision_manager::publish_event_tracked(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch)
    {
        return publish_and_notify(target, ev, epoch, delivery_mode::background);
    }

    publish_result supervision_manager::publish_heartbeat(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch)
    {
        // Skipping an observer is safe only for an event that is published
        // again soon, a terminal event is published once.
        HPX_ASSERT(!is_terminal(ev));
        return publish_and_notify(target, ev, epoch, delivery_mode::heartbeat)
            .result;
    }

    bool supervision_manager::background_delivery_pending(
        hpx::id_type const& target) const
    {
        std::scoped_lock<hpx::spinlock> l(mtx_);
        for (auto it = outstanding_deliveries_.lower_bound(
                 std::make_pair(target, static_cast<std::uint32_t>(0)));
            it != outstanding_deliveries_.end() && it->first.first == target;
            ++it)
        {
            if (in_progress(it->second.background))
            {
                return true;
            }
        }
        return false;
    }

    supervision_manager::tracked_publication
    supervision_manager::publish_and_notify(hpx::id_type const& target,
        event const ev, std::uint64_t const epoch, delivery_mode mode)
    {
        // Recording an event and registering its deliveries happen in one go,
        // see ordered_publications_mtx_: the deliveries to each locality are
        // registered in the order the events were recorded, and the
        // decisions below are taken on the state the event replaced.
        std::unique_lock<hpx::mutex> ordered(
            ordered_publications_mtx_, std::defer_lock);
        if (mode != delivery_mode::none)
        {
            ordered.lock();
        }

        auto [result, notification, had_state_before,
            activity_observers_snapshot, previous_event, previous_epoch, slot] =
            apply_event_and_resolve(target, ev, epoch, mode);
        if (result != publish_result::applied)
        {
            return {.result = result, .delivered = {}};
        }

        // Two kinds of event that are delivered in the background, in order
        // with the events published there before, although they were not
        // published that way:
        //
        // - A heartbeat that changes the state of target (e.g. running after
        //   a suspicion, losing_locality) is a change all observers have to
        //   get, it must not be skipped for a locality that is still busy.
        //   Only a heartbeat that repeats the current state may be skipped,
        //   the next one tells the same. (The first event of target stays a
        //   heartbeat: no delivery of target is outstanding then, it isn't
        //   skipped.)
        // - A synchronous non-terminal event published while events of
        //   target published in the background are still being delivered
        //   goes behind them: e.g. the started of a locality that left (its
        //   completed still being delivered) and joins again, and also the
        //   running that follows that started, which would otherwise
        //   overtake both. Every observer gets the end of the old epoch
        //   before the start of the new one, and the new epoch's events in
        //   the order they were recorded. Such an event isn't waited for;
        //   waiting for it would mean waiting for the earlier deliveries,
        //   which may be stuck, or run the callback that published this
        //   event. A terminal event published synchronously still may
        //   overtake them: each observer's agent latches it per target and
        //   drops what is left of its epoch (agent_server.cpp). Once nothing
        //   of target is pending in the background, synchronous events are
        //   delivered synchronously again. ordered_publications_mtx_ is held,
        //   so no delivery can be registered meanwhile: one that is pending
        //   now was so when the event was recorded.
        bool const changes_state = had_state_before &&
            (previous_event != notification.event ||
                previous_epoch != notification.epoch);
        if ((mode == delivery_mode::heartbeat && changes_state) ||
            (mode == delivery_mode::wait && had_state_before &&
                !is_terminal(ev) && background_delivery_pending(target)))
        {
            mode = delivery_mode::background;
        }

        // now fire event for all observers of this target
        auto const log_failure =
            [target, sequence = notification.event_sequence_number](
                hpx::future<void>&& f) {
                hpx::detail::try_catch_exception_ptr([&]() { f.get(); },
                    [&](std::exception_ptr const& e) {
                        log_failed_delivery(target, sequence, e);
                    });
            };

        std::vector<hpx::future<void>> deliveries =
            fire_events(target, notification, mode);

        // the deliveries are registered, see above
        if (ordered.owns_lock())
        {
            ordered.unlock();
        }

        // Only for the first event of target, if it is a heartbeat or
        // published in the background: ready once all of its observers were
        // notified.
        hpx::shared_future<void> all_delivered;

        // Only if published in the background: the same, for any event.
        hpx::shared_future<void> delivered;

        if (mode == delivery_mode::heartbeat)
        {
            // Not waited for: an observer whose locality crashed may not reply
            // before failure detection has fenced it, and no further heartbeat
            // would be sent to anybody until then.
            for (hpx::future<void>& f : deliveries)
            {
                f = f.then(hpx::launch::sync, log_failure);
            }
            if (!had_state_before)
            {
                all_delivered = hpx::when_all(HPX_MOVE(deliveries))
                                    .then(hpx::launch::sync, [](auto&&) {})
                                    .share();
            }
        }
        else if (mode == delivery_mode::background)
        {
            // Not waited for either, see publish_event_in_background(). The
            // failures are logged for each observer, the future that tells
            // when all of them are done can't fail.
            for (hpx::future<void>& f : deliveries)
            {
                f = f.then(hpx::launch::sync, log_failure);
            }
            delivered = hpx::when_all(HPX_MOVE(deliveries))
                            .then(hpx::launch::sync, [](auto&&) {})
                            .share();
            if (!had_state_before)
            {
                all_delivered = delivered;
            }
        }
        else
        {
            // all deliveries are on their way already
            for (hpx::future<void>& f : deliveries)
            {
                log_failure(HPX_MOVE(f));
            }
        }

        // Delivery ordering: per-target register_observer callbacks (above)
        // fire before activity-observer callbacks (below), both synchronous for
        // local delivery. Only a target's very first publish_event ever
        // triggers activity_transition::first_event; later publications never
        // repeat it (and never trigger a deactivation, since latched state does
        // not disappear on the publishing path).
        if (!had_state_before)
        {
            activity_notification const activity_notification{.actor = target,
                .state = activity_state::active,
                .transition = activity_transition::first_event,
                .event_time = notification.event_time,
                .epoch = notification.epoch};

            // Delivered right away, unless an earlier activity notification
            // for target is still being delivered (see register_observer()):
            // it is delivered after that one then, without waiting for it
            // here (see reserve_activity_notification_locked()). A heartbeat
            // never waits for it.
            HPX_ASSERT(slot);
            deliver_activity_notification_in_order(HPX_MOVE(*slot),
                activity_notification, HPX_MOVE(activity_observers_snapshot),
                HPX_MOVE(all_delivered));
        }

        return {.result = publish_result::applied,
            .delivered = HPX_MOVE(delivered)};
    }

    publish_result supervision_manager::publish_event_no_notify(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch)
    {
        return apply_event_and_resolve(target, ev, epoch, delivery_mode::none)
            .result;
    }

    std::vector<hpx::future<void>> supervision_manager::fire_events(
        hpx::id_type const& target,
        lifecycle_event_notification const& notification,
        delivery_mode const mode)
    {
        HPX_ASSERT(mode != delivery_mode::none);

        struct observer_to_notify
        {
            hpx::id_type agent;

            // The notification of target's current state register_observer()
            // sent it, if that wasn't delivered yet: this event has to be
            // delivered after it, see wait_for_initial_notification().
            std::shared_ptr<initial_delivery_state> initial;
        };

        // The delivery of the event to the observers on one locality.
        struct locality_delivery
        {
            std::vector<observer_to_notify> observers;

            // An earlier heartbeat that wasn't delivered to all observers on
            // the locality yet, if any: this event has to be delivered after
            // it.
            hpx::shared_future<void> heartbeat;

            // Only if this event is published in the background: the event
            // published in the background before it, if any, which has to be
            // delivered first (see outstanding_delivery::background).
            hpx::shared_future<void> previous;

            // Only if this event is a heartbeat or published in the
            // background: made ready once it was delivered, registered in
            // outstanding_deliveries_ (for a heartbeat with the given id, as
            // outstanding_delivery::background otherwise).
            std::optional<hpx::promise<void>> delivered;
            std::uint64_t id = 0;

            // Whether the notification of target's current state is still
            // pending for one of the observers.
            bool initial_pending = false;
        };

        std::map<std::uint32_t, locality_delivery> localities;
        std::vector<hpx::future<void>> result;
        {
            std::unique_lock<hpx::spinlock> l(mtx_);
            if (auto const it = observers_.find(target); it != observers_.end())
            {
                for (observer_entry const& entry : it->second)
                {
                    locality_delivery& delivery =
                        localities[naming::get_locality_id_from_gid(
                            entry.agent.get_gid())];

                    // Checked for observers of other epochs as well: their
                    // callbacks keep the locality busy, too.
                    observer_to_notify o{.agent = entry.agent, .initial = {}};
                    if (auto const pending_it =
                            pending_initial_notifications_.find(
                                std::make_pair(target, entry.agent));
                        pending_it != pending_initial_notifications_.end() &&
                        !pending_it->second->delivered.is_ready())
                    {
                        o.initial = pending_it->second;
                        delivery.initial_pending = true;
                    }

                    // An observer scoped to a specific epoch does not get
                    // notified of events published under any other epoch.
                    if (entry.epoch_filter != static_cast<std::uint64_t>(-1) &&
                        entry.epoch_filter != notification.epoch)
                    {
                        continue;
                    }
                    delivery.observers.push_back(HPX_MOVE(o));
                }
            }

            // Before anything is recorded below: each entry recorded there has
            // to be removed again by a delivery.
            result.reserve(localities.size());

            for (auto it = localities.begin(); it != localities.end(); /**/)
            {
                auto& [locality, delivery] = *it;

                // all observers there are scoped to other epochs
                if (delivery.observers.empty())
                {
                    it = localities.erase(it);
                    continue;
                }

                // Don't queue up heartbeats for a locality that is still busy
                // with an earlier notification, the next one tells it the
                // same.
                if (mode == delivery_mode::heartbeat &&
                    delivery.initial_pending)
                {
                    it = localities.erase(it);
                    continue;
                }

                // An entry that exists already has a delivery that isn't
                // done yet, see finish_delivery().
                auto const [outstanding_it, is_idle] =
                    outstanding_deliveries_.try_emplace(
                        std::make_pair(target, locality));
                outstanding_delivery& outstanding = outstanding_it->second;

                if (mode == delivery_mode::heartbeat)
                {
                    // busy with an earlier event, see above
                    if (!is_idle)
                    {
                        it = localities.erase(it);
                        continue;
                    }

                    delivery.delivered.emplace();
                    delivery.id = ++next_delivery_id_;
                    outstanding.heartbeat = pending_delivery{.id = delivery.id,
                        .delivered = delivery.delivered->get_future().share()};
                }
                else
                {
                    // Waits for a heartbeat, but not for other events: a
                    // callback handling one of those may publish this one, and
                    // waiting for it would never end.
                    delivery.heartbeat = outstanding.heartbeat.delivered;

                    // An event published in the background waits for the one
                    // published in the background before it, too: nobody
                    // waits for it, so a callback may publish the next one.
                    if (mode == delivery_mode::background)
                    {
                        delivery.previous = outstanding.background;
                        delivery.delivered.emplace();
                        outstanding.background =
                            delivery.delivered->get_future().share();
                    }
                    ++outstanding.events;
                }
                ++it;
            }
        }

        // The observers on one locality are notified one after the other, so
        // that their callbacks don't run at the same time. Different
        // localities are independent of each other: one that crashed after it
        // received the event doesn't reply until failure detection has fenced
        // it, and must not keep the others from getting the event. They would
        // miss the heartbeats of this locality otherwise, and could fence it
        // although it is alive.
        for (auto& entry : localities)
        {
            // no structured binding: those can't be captured by the lambda
            // below with all compilers
            std::uint32_t const locality = entry.first;
            locality_delivery& delivery = entry.second;

            auto start_delivery = [&]() -> hpx::future<void> {
                hpx::future<void> f = delivery.heartbeat.valid() ?
                    delivery.heartbeat.then(hpx::launch::sync,
                        [](hpx::shared_future<void> const&) {}) :
                    hpx::make_ready_future();

                // After the event published in the background before this
                // one. Whether that was delivered doesn't matter (its failures
                // were logged), only that it is done.
                if (delivery.previous.valid())
                {
                    f = f.then(hpx::launch::sync,
                        [previous = HPX_MOVE(delivery.previous)](
                            hpx::future<void>&&) -> hpx::future<void> {
                            return previous.then(hpx::launch::sync,
                                [](hpx::shared_future<void> const&) {});
                        });
                }

                // An exception thrown while sending the event ends up in the
                // future as well, so that the other observers still get the
                // event. The continuations run where the previous delivery
                // completes, they only send the event.
                for (observer_to_notify& o : delivery.observers)
                {
                    f = f.then(hpx::launch::sync,
                        [this, target, notification, o = HPX_MOVE(o)](
                            hpx::future<void>&& previous) -> hpx::future<void> {
                            hpx::detail::try_catch_exception_ptr(
                                [&]() { previous.get(); },
                                [&](std::exception_ptr const& e) {
                                    log_failed_delivery(target,
                                        notification.event_sequence_number, e);
                                });

                            if (!o.initial)
                            {
                                return fire_event(
                                    target, o.agent, notification);
                            }
                            return wait_for_initial_notification(
                                target, o.agent, o.initial)
                                .then(hpx::launch::sync,
                                    [this, target, agent = o.agent,
                                        notification](hpx::future<void>&&) {
                                        return fire_event(
                                            target, agent, notification);
                                    });
                        });
                }

                return f.then(hpx::launch::sync,
                    [this, target, locality, id = delivery.id,
                        delivered = HPX_MOVE(delivery.delivered)](
                        hpx::future<void>&& last) mutable {
                        finish_delivery(target, locality, id);
                        if (delivered)
                        {
                            delivered->set_value();
                        }
                        last.get();    // rethrow exception, if any
                    });
            };

            // The entry recorded above must not stay behind if this fails, all
            // later heartbeats would skip the locality. A heartbeat's promise
            // is broken then, which releases the events waiting for it.
            result.push_back(hpx::detail::try_catch_exception_ptr(
                start_delivery, [&](std::exception_ptr const& e) {
                    finish_delivery(target, locality, delivery.id);
                    return hpx::make_exceptional_future<void>(e);
                }));
        }
        return result;
    }

    void supervision_manager::finish_delivery(hpx::id_type const& target,
        std::uint32_t const locality, std::uint64_t const heartbeat_id)
    {
        std::scoped_lock<hpx::spinlock> l(mtx_);

        auto const it =
            outstanding_deliveries_.find(std::make_pair(target, locality));
        HPX_ASSERT(it != outstanding_deliveries_.end());

        outstanding_delivery& outstanding = it->second;
        if (heartbeat_id != 0)
        {
            // there is at most one heartbeat at a time
            HPX_ASSERT(outstanding.heartbeat.id == heartbeat_id);
            outstanding.heartbeat = pending_delivery{};
        }
        else
        {
            HPX_ASSERT(outstanding.events != 0);
            --outstanding.events;
        }

        // an entry exists only while something is outstanding
        if (outstanding.events == 0 && outstanding.heartbeat.id == 0)
        {
            outstanding_deliveries_.erase(it);
        }
    }

    hpx::future<void> supervision_manager::fire_event(
        hpx::id_type const& target, hpx::id_type const& agent,
        lifecycle_event_notification notification)
    {
        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            // check again if the agent is still registered as an observer for
            // the given target
            auto const it2 = observers_.find(target);
            if (it2 == observers_.end())
            {
                return hpx::make_ready_future(true);
            }

            if (std::ranges::find(it2->second, agent, &observer_entry::agent) ==
                it2->second.end())
            {
                return hpx::make_ready_future(true);
            }
        }

        // prevent the agent callback from being run inline as it may block
        using action_type = agent_component::invoke_if_active_action;
        auto fut = hpx::async(
            hpx::launch::task, action_type(), agent, HPX_MOVE(notification));

        return fut.then([this, target, agent](hpx::future<bool>&& f) mutable {
            bool keep_registered = true;

            std::exception_ptr ep;
            hpx::detail::try_catch_exception_ptr(
                [&]() { keep_registered = f.get(); },
                [&](std::exception_ptr const& e) {
                    // If the observer's locality went away (e.g. it was
                    // killed), the delivery failed because of the observer,
                    // not because of target. Drop the observer instead of
                    // reporting the failure: the caller would record it as
                    // target having failed, fencing a healthy target. Any
                    // other failure (e.g. the callback threw) is reported as
                    // before.
                    if (is_observer_locality_lost(agent, e))
                    {
                        keep_registered = false;
                    }
                    else
                    {
                        ep = e;
                    }
                });

            if (!keep_registered)
            {
                drop_lost_observer(target, agent);
            }

            // rethrow exception, if any
            if (ep)
            {
                std::rethrow_exception(ep);
            }
        });
    }

    void supervision_manager::drop_lost_observer(hpx::id_type const& target,
        hpx::id_type const& agent,
        std::shared_ptr<initial_delivery_state> const& notification)
    {
        bool deactivated = false;

        // Snapshot of activity_observers_ taken in the very same mtx_
        // critical section as the observers_/activated_at_ mutation below,
        // if it happens; see the matching comment in publish_event() for why
        // this must not instead be taken later, after mtx_ has already been
        // released.
        std::vector<observer_entry> activity_observers_snapshot;

        // see reserve_activity_notification_locked()
        std::optional<activity_slot> slot;

        // the epoch of target when agent was removed: completing the
        // notification below lets the events waiting for it go on, which may
        // advance the epoch before the activity notification is delivered
        std::uint64_t epoch = 0;

        {
            // remove observer from the given target
            using unique_lock = std::unique_lock<hpx::spinlock>;

            unique_lock l(mtx_);
            util::ignore_while_checking<unique_lock> il(&l);

            deactivated = unregister_observer_target(target, agent);
            remove_target_from_agents_locked(l, agent, target);

            // Only truly untracked (per the has-ever-published/
            // has-observers predicate used by
            // register_activity_observer()'s replay logic) once
            // it also has no states_ entry; a target that has published
            // at least one event stays tracked even after its last
            // observer is removed.
            if (deactivated && !states_.contains(target))
            {
                activated_at_.erase(target);
            }

            if (deactivated)
            {
                activity_observers_snapshot = activity_observers_;
                slot = reserve_activity_notification_locked(l, target);
                if (auto const it = states_.find(target); it != states_.end())
                {
                    epoch = it->second.epoch;
                }
            }
        }

        // agent is unregistered: the events waiting for the notification
        // skip it now, they need not wait for the activity notification
        if (notification)
        {
            complete_initial_notification(target, agent, notification);
        }

        // Fired with mtx_ released, mirroring unregister_observer() below.
        // If agent was target's first observer, this may run before the
        // first_observer notification was delivered, which waits for the
        // delivery to agent of the notification of target's current state
        // (see register_observer()): this notification is then delivered
        // after it, asynchronously (see
        // reserve_activity_notification_locked()), waiting for it here would
        // never end.
        if (deactivated)
        {
            activity_notification const activity_notification{.actor = target,
                .state = activity_state::inactive,
                .transition = activity_transition::last_observer_unregistered,
                .event_time = std::chrono::steady_clock::now(),
                .epoch = epoch};

            deliver_activity_notification_in_order(HPX_MOVE(*slot),
                activity_notification, HPX_MOVE(activity_observers_snapshot));
        }
    }

    void supervision_manager::initial_delivery_state::complete()
    {
        if (!completed.exchange(true, std::memory_order_acq_rel))
        {
            promise.set_value();
        }
    }

    void supervision_manager::complete_initial_notification(
        hpx::id_type const& target, hpx::id_type const& agent,
        std::shared_ptr<initial_delivery_state> const& notification)
    {
        {
            std::scoped_lock<hpx::spinlock> l(mtx_);

            // a later registration of agent may have replaced the entry
            if (auto const it = pending_initial_notifications_.find(
                    std::make_pair(target, agent));
                it != pending_initial_notifications_.end() &&
                it->second == notification)
            {
                pending_initial_notifications_.erase(it);
            }
        }

        // with mtx_ released: this runs the continuations of the events that
        // wait for the notification
        notification->complete();
    }

    hpx::future<void> supervision_manager::wait_for_initial_notification(
        hpx::id_type const& target, hpx::id_type const& agent,
        std::shared_ptr<initial_delivery_state> notification)
    {
        // A local observer can't become unreachable: its reply comes.
        std::uint32_t const agent_locality =
            naming::get_locality_id_from_gid(agent.get_gid());
        if (notification->delivered.is_ready() ||
            agent_locality == agas::get_locality_id())
        {
            return notification->delivered.then(
                hpx::launch::sync, [](hpx::shared_future<void> const&) {});
        }

        // One task probes for all events that wait for the notification, on
        // a thread of its own, as it waits. This happens only if an event is
        // published while the notification is on its way.
        if (!notification->probing.exchange(true, std::memory_order_acquire))
        {
            // The task holds the state only while it runs. Nothing may
            // escape it: if it fails (no memory), the next event that waits
            // starts the probing again, as it does if the task can't be
            // created.
            auto reset_probing = hpx::experimental::scope_fail([&]() noexcept {
                notification->probing.store(false, std::memory_order_release);
            });
            hpx::post([this, target, agent, agent_locality,
                          weak = std::weak_ptr(notification)]() {
                auto const state = weak.lock();
                if (!state)
                {
                    return;
                }
                hpx::detail::try_catch_exception_ptr(
                    [&]() {
                        probe_until_delivered(
                            target, agent, agent_locality, state);
                    },
                    [&](std::exception_ptr const& e) {
                        LRT_(warning).format(
                            "supervision_manager: probing the locality of "
                            "observer {} of target {} failed: {}",
                            agent, target, hpx::get_error_what(e));
                        state->probing.store(false, std::memory_order_release);
                    });
            });
        }

        // The events wait for the notification, not for the task: the task
        // may still deliver the activity notification of a dropped observer
        // once it completed the notification (see drop_lost_observer()).
        return notification->delivered.then(
            hpx::launch::sync, [](hpx::shared_future<void> const&) {});
    }

    void supervision_manager::probe_until_delivered(hpx::id_type const& target,
        hpx::id_type const& agent, std::uint32_t const agent_locality,
        std::shared_ptr<initial_delivery_state> const& notification)
    {
        // The probes not answered yet, also those of a task before that
        // failed. A new one is sent every round, as one that was sent before
        // the locality died may never be answered, but only while fewer than
        // max_unanswered_probes are outstanding: dropping a probe's future
        // wouldn't end the call. The room is reserved before any is sent, so
        // that no probe is sent and then lost because it can't be stored.
        auto& probes = notification->probes;
        probes.reserve(max_unanswered_probes);
        while (notification->delivered.wait_for(
                   initial_notification_probe_interval) !=
            hpx::future_status::ready)
        {
            // A probe is classified in the same pass that removes it: once it
            // is ready, its result doesn't change anymore.
            bool lost = parcelset::locality_was_disconnected(agent_locality);
            std::erase_if(
                probes, [&](hpx::future<lifecycle_state> const& probe) {
                    if (!probe.is_ready())
                    {
                        return false;
                    }
                    lost = lost ||
                        (probe.has_exception() &&
                            is_observer_locality_lost(
                                agent, probe.get_exception_ptr()));
                    return true;
                });

            if (lost)
            {
                // The locality is gone, nothing can be delivered to agent
                // anymore. Drop it before the notification is completed: the
                // events waiting for it are not delivered to agent then, so
                // that it can't get them before the notification if it was
                // alive after all.
                LRT_(warning).format(
                    "supervision_manager: the locality of observer {} of "
                    "target {} is lost before it answered the notification of "
                    "the target's current state, the observer is dropped",
                    agent, target);

                drop_lost_observer(target, agent, notification);
                return;
            }

            if (probes.size() < max_unanswered_probes)
            {
                probes.push_back(probe_locality(agent_locality, agent));
            }
        }
    }

    hpx::id_type supervision_manager::register_observer(
        hpx::id_type const& target, hpx::id_type const& agent,
        std::uint64_t const epoch_filter)
    {
        std::optional<lifecycle_event_notification> initial_notification;

        // Captured before observers_[target] is (possibly) mutated below: true
        // only if target currently has no per-target observer at all, i.e. the
        // entry this call adds below will be its first. Drives the
        // activity_transition::first_observer notification fired further down.
        bool target_had_no_observers;

        // Set under mtx_ below, alongside activated_at_, only if
        // target_had_no_observers; reused below (once mtx_ has been released)
        // as the first_observer notification's event_time, so it agrees with
        // the time register_activity_observer()'s replay logic records
        // as this target's original activation time.
        std::chrono::steady_clock::time_point activation_time;

        // Snapshot of activity_observers_ taken in the very same mtx_
        // critical section as the observers_/activated_at_ mutation below;
        // see the matching comment in publish_event() for why this must not
        // instead be taken later, after mtx_ has already been released.
        std::vector<observer_entry> activity_observers_snapshot;

        // Completed once the initial notification was delivered, registered
        // in pending_initial_notifications_ under mtx_ below, so that every
        // event fire_events() delivers to agent later waits for it.
        std::shared_ptr<initial_delivery_state> initial_delivery;
        hpx::shared_future<void> initial_delivered_future;

        // see reserve_activity_notification_locked()
        std::optional<activity_slot> slot;

        // The delivery of the last event of target published in the background
        // to the observers on agent's locality, if it isn't done yet: the
        // initial notification is sent after it, see below.
        hpx::shared_future<void> earlier_background;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            // A locality that is leaving does not start waiting for a new
            // observer (see refuse_new_observers()).
            if (refusing_observers_.load(std::memory_order_acquire))
            {
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::service_unavailable,
                    "supervision_manager::register_observer",
                    "locality {} does not accept new observers anymore: it "
                    "is leaving (hpx::supervision::finalize() was called)",
                    agas::get_locality_id());
            }

            // insert observer into table of registered observers
            auto it = observers_.find(target);
            target_had_no_observers = (it == observers_.end());
            if (target_had_no_observers)
            {
                auto [it2, inserted] = observers_.insert(
                    std::make_pair(target, std::vector<observer_entry>()));
                if (!inserted)
                {
                    l.unlock();

                    HPX_THROW_EXCEPTION(hpx::error::no_success,
                        "supervision_manager::register_observer",
                        "failed to register observer");
                }
                it = it2;
            }
            else if (std::ranges::find(it->second, agent,
                         &observer_entry::agent) != it->second.end())
            {
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::no_success,
                    "supervision_manager::register_observer",
                    "observer already registered for target");
            }

            it->second.push_back(
                observer_entry{.agent = agent, .epoch_filter = epoch_filter});

            // insert into inverse lookup table as well
            auto it2 = agents_.find(agent);
            if (it2 == agents_.end())
            {
                auto const [it3, inserted] = agents_.insert(
                    std::make_pair(agent, std::vector<hpx::id_type>()));
                if (!inserted)
                {
                    l.unlock();

                    HPX_THROW_EXCEPTION(hpx::error::no_success,
                        "supervision_manager::register_observer",
                        "failed to register observer");
                }
                it2 = it3;
            }

            // Sanity check: the observers_/agents_ invariant should already
            // guarantee this can't happen given the check above; catches future
            // code paths that mutate one map without the other.
            HPX_ASSERT(
                std::ranges::find(it2->second, target) == it2->second.end());

            it2->second.push_back(target);

            // Record the target's original activation time for
            // register_activity_observer()'s replay logic, guarded by
            // try_emplace() so a target that was already activated via
            // publish_event() (first_event) keeps that earlier time.
            if (target_had_no_observers)
            {
                activation_time = std::chrono::steady_clock::now();
                activated_at_.try_emplace(target, activation_time);

                // See activity_observers_snapshot above: must be taken here,
                // before mtx_ is released below, not later after mtx_ has
                // already been released.
                activity_observers_snapshot = activity_observers_;
                slot = reserve_activity_notification_locked(l, target, true);
            }

            // An existing target gets an initial notification. Keep a value
            // snapshot: do not let a subsequent publish replace its contents.
            // A freshly-registered observer scoped to a specific epoch
            // (epoch_filter engaged) does not receive this snapshot if it
            // belongs to a different epoch, for consistency with the
            // filtering applied in fire_events.
            if (auto const it3 = states_.find(target); it3 != states_.end())
            {
                if (lifecycle_state const& state = it3->second;
                    epoch_filter == static_cast<std::uint64_t>(-1) ||
                    epoch_filter == state.epoch)
                {
                    initial_notification = lifecycle_event_notification{
                        .actor = target,
                        .event = state.last_event,
                        .event_time = state.timestamp,
                        .event_sequence_number = state.event_sequence_number,
                        .epoch = state.epoch,
                        .ec = state.ec};

                    initial_delivery =
                        std::make_shared<initial_delivery_state>();
                    initial_delivered_future = initial_delivery->delivered;
                    pending_initial_notifications_.insert_or_assign(
                        std::make_pair(target, agent), initial_delivery);

                    // The observers on agent's locality may still be busy
                    // with events of target published in the background
                    // before (see fire_events()). The initial notification
                    // tells the state after them, and goes to agent's
                    // locality after them as well. Sent right away, it could
                    // overtake them there: e.g. two registries on one
                    // locality share the state they mirror for a peer, and a
                    // registry that joins the peer while the end of its
                    // previous epoch (completed) is still being delivered to
                    // the other one would mirror the new epoch first. The end
                    // of the previous one would then arrive outdated, and
                    // the observers of the mirrored state would never get it.
                    if (auto const outstanding_it =
                            outstanding_deliveries_.find(std::make_pair(target,
                                naming::get_locality_id_from_gid(
                                    agent.get_gid())));
                        outstanding_it != outstanding_deliveries_.end() &&
                        in_progress(outstanding_it->second.background))
                    {
                        earlier_background = outstanding_it->second.background;
                    }
                }
            }
        }

        // Testing infrastructure support
        if (auto const hook = get_register_observer_snapshot_hook())
        {
            hook();
        }

        // Now send the initial notification to the new observer, without
        // waiting for it to be delivered: for a remote agent this would make
        // this thread wait for the agent's locality, which may die meanwhile.
        // Nothing would complete the call then if this locality isn't
        // monitoring that one (anymore), e.g. because it is leaving, and the
        // waiting thread would keep this locality from stopping.
        if (initial_notification)
        {
            // Capture the sequence number before the notification is moved out
            // below, for the log entry of a failed delivery.
            auto const initial_sequence =
                initial_notification->event_sequence_number;

            // After the events published in the background before, if their
            // delivery to agent's locality isn't done yet (see above). Not
            // waited for here either. If that delivery never ends (an observer
            // there is stuck for good), neither does this one: an event
            // published later completes the initial notification then, see
            // wait_for_initial_notification().
            auto send = [this, target, agent,
                            notification = HPX_MOVE(*initial_notification)](
                            auto&&...) mutable -> hpx::future<void> {
                return hpx::detail::try_catch_exception_ptr(
                    [&]() {
                        return fire_event(
                            target, agent, HPX_MOVE(notification));
                    },
                    [&](std::exception_ptr const& e) {
                        return hpx::make_exceptional_future<void>(e);
                    });
            };
            hpx::future<void> f = earlier_background.valid() ?
                earlier_background.then(hpx::launch::sync, HPX_MOVE(send)) :
                send();

            // Runs where the delivery completes: the bookkeeping below only
            // takes mtx_ briefly, and the events that
            // wait for this delivery are sent without waiting for them.
            // If agent's locality dies before it replies, nothing may ever
            // complete f: an event published later completes the notification
            // instead, see wait_for_initial_notification().
            f.then(hpx::launch::sync,
                [this, target, agent, initial_sequence,
                    delivery = HPX_MOVE(initial_delivery)](
                    hpx::future<void>&& result) {
                    hpx::detail::try_catch_exception_ptr(
                        [&]() { result.get(); },
                        [&](std::exception_ptr const& e) {
                            log_failed_delivery(target, initial_sequence, e);
                        });

                    complete_initial_notification(target, agent, delivery);
                });
        }

        // Delivery ordering: the per-target register_observer replay above is
        // delivered before this activity-observer notification, which is
        // delivered asynchronously as well (see above).
        if (target_had_no_observers)
        {
            activity_notification const activity_notification{.actor = target,
                .state = activity_state::active,
                .transition = activity_transition::first_observer,
                .event_time = activation_time,
                .epoch = current_epoch_for(target)};

            HPX_ASSERT(slot);
            deliver_activity_notification_in_order(HPX_MOVE(*slot),
                activity_notification, HPX_MOVE(activity_observers_snapshot),
                initial_delivered_future);
        }

        return agent;
    }

    // Returns true if this removed the last remaining per-target observer for
    // `target` (its observer count just transitioned from one to zero); the
    // caller is responsible for firing the corresponding
    // activity_transition::last_observer_unregistered notification once
    // mtx_ has been released (this function is always called with mtx_
    // already held).
    bool supervision_manager::unregister_observer_target(
        hpx::id_type const& target, hpx::id_type const& observer_handle)
    {
        if (auto const it = observers_.find(target); it != observers_.end())
        {
            // it2 refers to observer in observer target list

            // delete observer from list
            if (auto const it2 = std::ranges::find(
                    it->second, observer_handle, &observer_entry::agent);
                it2 != it->second.end())
            {
                it->second.erase(it2);
            }

            // delete list of targets from given observer
            if (it->second.empty())
            {
                observers_.erase(it);
                return true;
            }
        }
        return false;
    }

    std::uint64_t supervision_manager::current_epoch_for(
        hpx::id_type const& target) const
    {
        std::scoped_lock<hpx::spinlock> l(mtx_);
        auto const it = states_.find(target);
        return it != states_.end() ? it->second.epoch : 0;
    }

    void supervision_manager::unregister_observer(
        hpx::id_type const& observer_handle)
    {
        // Targets whose last per-target observer was just removed by this call;
        // the corresponding activity_transition::last_observer_unregistered
        // notifications are fired below, once mtx_ has been released.
        std::vector<hpx::id_type> deactivated_targets;

        // the activity notifications for deactivated_targets, see
        // reserve_activity_notification_locked()
        std::vector<activity_slot> slots;

        // Snapshot of activity_observers_ taken in the very same mtx_
        // critical section as the observers_/activated_at_ mutations below,
        // and reused for every target in deactivated_targets below (a single
        // snapshot is valid for all of them, since none of this function's
        // own mutations touch activity_observers_); see the matching comment
        // in publish_event() for why this must not instead be taken later,
        // after mtx_ has already been released.
        std::vector<observer_entry> activity_observers_snapshot;

        {
            // remove observer from all targets
            std::unique_lock<hpx::spinlock> l(mtx_);

            // locate targets the given observer was registered to
            if (auto const it = agents_.find(observer_handle);
                it != agents_.end())
            {
                // remove observer from all targets
                for (hpx::id_type const& target : it->second)
                {
                    if (unregister_observer_target(target, observer_handle))
                    {
                        deactivated_targets.push_back(target);

                        // See the matching comment in fire_event(): only erase
                        // activated_at_ if target is also not tracked via
                        // states_ (i.e. it never published an event).
                        if (!states_.contains(target))
                        {
                            activated_at_.erase(target);
                        }
                    }
                }
                agents_.erase(it);
            }
            else if (std::ranges::find(activity_observers_, observer_handle,
                         &observer_entry::agent) != activity_observers_.end())
            {
                // observer_handle was not registered via register_observer(),
                // but was found registered via register_activity_observer():
                // reject it before touching any state or dispatching
                // deactivate_and_wait below.
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "supervision_manager::unregister_observer",
                    "observer_handle was not returned by "
                    "register_observer()");
            }
            else
            {
                // observer_handle was never returned by either registration
                // API.
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "supervision_manager::unregister_observer",
                    "observer_handle does not represent a handle "
                    "previously "
                    "returned by register_observer()");
            }

            if (!deactivated_targets.empty())
            {
                activity_observers_snapshot = activity_observers_;

                slots.reserve(deactivated_targets.size());
                for (hpx::id_type const& target : deactivated_targets)
                {
                    slots.push_back(
                        reserve_activity_notification_locked(l, target));
                }
            }
        }

        // Delivered right away, unless an earlier activity notification for
        // the same target is still being delivered (see register_observer()):
        // it is delivered after that one then, without waiting for it here
        // (see reserve_activity_notification_locked()).
        for (std::size_t i = 0; i != deactivated_targets.size(); ++i)
        {
            hpx::id_type const& target = deactivated_targets[i];
            activity_notification const activity_notification{.actor = target,
                .state = activity_state::inactive,
                .transition = activity_transition::last_observer_unregistered,
                .event_time = std::chrono::steady_clock::now(),
                .epoch = current_epoch_for(target)};

            deliver_activity_notification_in_order(HPX_MOVE(slots[i]),
                activity_notification, activity_observers_snapshot);
        }

        // A delivery action that was already queued may still reach the agent.
        // deactivate_and_wait fences such actions and drains any callback that
        // had already begun before this call returns.

        // prevent the agent callback from being run inline as it may block
        using action_type = agent_component::deactivate_and_wait_action;
        hpx::async(hpx::launch::task, action_type(), observer_handle).get();
    }

    // Removes the target from the agent's entry in agents_ (the agent ->
    // targets inverse map) and erases the entry entirely once it becomes empty.
    void supervision_manager::remove_target_from_agents_locked(
        std::unique_lock<hpx::spinlock>& l, hpx::id_type const& agent,
        hpx::id_type const& target)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        if (auto const it = agents_.find(agent); it != agents_.end())
        {
            std::erase(it->second, target);
            if (it->second.empty())
            {
                agents_.erase(it);
            }
        }
    }

    // Clears all locally tracked state for `target`: its recorded lifecycle
    // state (states_), any per-target observers still registered for it
    // (observers_, along with their corresponding entries in the agents_
    // inverse lookup), and its activated_at_ entry. Unlike
    // unregister_observer_target(), which removes a single observer_handle's
    // entry for a target and leaves its recorded lifecycle state intact, this
    // forgets every bit of local state associated with target, regardless of
    // any specific observer handle.
    void supervision_manager::remove_target(hpx::id_type const& target)
    {
        // Targets are considered tracked (see register_activity_observer()'s
        // replay logic) if they have a recorded lifecycle state or at least one
        // registered observer; captured before either map is mutated below to
        // decide whether a deactivation notification is warranted.
        bool was_tracked = false;

        // The epoch target was in immediately before its state was removed,
        // captured before state_ is erased below, for use in the
        // activity_transition::last_observer_unregistered notification fired
        // once mtx_ has been released (mirrors unregister_observer()).
        std::uint64_t epoch_at_removal = 0;

        // Snapshot of activity_observers_ taken in the very same mtx_ critical
        // section as the states_/observers_/activated_at_ mutations below; see
        // the matching comment in publish_event() for why this must not instead
        // be taken later, after mtx_ has already been released.
        std::vector<observer_entry> activity_observers_snapshot;

        // waiters registered for this target (all epochs)
        stale_waiters_t stale_waiters;

        // see reserve_activity_notification_locked()
        std::optional<activity_slot> slot;

        {
            using unique_lock = std::unique_lock<hpx::spinlock>;

            unique_lock l(mtx_);
            util::ignore_while_checking<unique_lock> il(&l);

            if (auto const it2 = states_.find(target); it2 != states_.end())
            {
                was_tracked = true;
                epoch_at_removal = it2->second.epoch;
            }

            if (auto const it = observers_.find(target); it != observers_.end())
            {
                was_tracked = true;
                for (auto const& [agent, _] : it->second)
                {
                    // remove target from agents
                    remove_target_from_agents_locked(l, agent, target);
                }
                observers_.erase(it);
            }

            states_.erase(target);
            activated_at_.erase(target);

            // Drain every waiter registered for this target (all epochs) while
            // still holding mtx_, so none are left to be picked up later by the
            // deadline-based sweep.
            stale_waiters = drain_all_waiters_for_target_locked(l, target);

            if (was_tracked)
            {
                activity_observers_snapshot = activity_observers_;
                slot = reserve_activity_notification_locked(l, target);
            }
        }

        // Resolve the drained waiters' futures immediately with an explicit
        // exception, instead of letting them sit until their deadline expires.
        if (!stale_waiters.empty())
        {
            invalidate_stale_waiters(target, epoch_at_removal, stale_waiters);
        }

        if (was_tracked)
        {
            activity_notification const activity_notification{.actor = target,
                .state = activity_state::inactive,
                .transition = activity_transition::last_observer_unregistered,
                .event_time = std::chrono::steady_clock::now(),
                .epoch = epoch_at_removal};

            // Delivered right away, unless an earlier activity notification
            // for target is still being delivered (see register_observer()):
            // it is delivered after that one then, without waiting for it
            // here (see reserve_activity_notification_locked()).
            HPX_ASSERT(slot);
            deliver_activity_notification_in_order(HPX_MOVE(*slot),
                activity_notification, HPX_MOVE(activity_observers_snapshot));
        }
    }

    hpx::future<void> supervision_manager::deliver_activity_notification(
        activity_notification const& notification,
        std::vector<observer_entry> const& observers)
    {
        for (auto const& [observer, filter] : observers)
        {
            // An observer scoped to a specific epoch does not get notified of
            // transitions recorded under any other epoch.
            if (filter != static_cast<std::uint64_t>(-1) &&
                filter != notification.epoch)
            {
                continue;
            }

            hpx::detail::try_catch_exception_ptr(
                [&]() { fire_activity_event(observer, notification).get(); },
                [&](std::exception_ptr const&) {
                    // Best effort: one activity observer's failure must not
                    // prevent delivery to the remaining activity observers,
                    // and it doesn't change the state of the target, as for
                    // the per-target observers (see log_failed_delivery()).
                });
        }

        return hpx::make_ready_future();
    }

    supervision_manager::activity_slot
    supervision_manager::reserve_activity_notification_locked(
        [[maybe_unused]] std::unique_lock<hpx::spinlock>& l,
        hpx::id_type const& target, bool const asynchronous)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        activity_slot slot;
        slot.id = ++next_delivery_id_;
        slot.delivered_future = slot.delivered.get_future().share();

        // Wait for the last asynchronous notification for target, if it was
        // not delivered yet.
        auto const it = pending_activity_notifications_.find(target);
        if (it != pending_activity_notifications_.end() &&
            !it->second.delivered.is_ready())
        {
            slot.predecessor = it->second.delivered;
        }

        // A notification that has to wait for an earlier one is delivered
        // asynchronously as well: the caller may be a callback invoked for
        // that one, see the declaration. Later notifications wait for an
        // asynchronous one.
        slot.asynchronous = asynchronous || slot.predecessor.valid();
        if (slot.asynchronous)
        {
            pending_activity_notifications_.insert_or_assign(target,
                pending_delivery{
                    .id = slot.id, .delivered = slot.delivered_future});
        }
        return slot;
    }

    void supervision_manager::deliver_activity_notification_in_order(
        activity_slot slot, activity_notification const& notification,
        std::vector<observer_entry> observers, hpx::shared_future<void> after)
    {
        auto deliver = [this, id = slot.id,
                           delivered = HPX_MOVE(slot.delivered), notification,
                           observers = HPX_MOVE(observers)]() mutable {
            // best effort, see deliver_activity_notification()
            hpx::detail::try_catch_exception_ptr(
                [&]() {
                    deliver_activity_notification(notification, observers)
                        .get();
                },
                [](std::exception_ptr const&) {});

            // A later notification for the target replaced the entry already
            // if there is one, it waits for this one by itself.
            {
                std::scoped_lock<hpx::spinlock> l(mtx_);
                if (auto const it = pending_activity_notifications_.find(
                        notification.actor);
                    it != pending_activity_notifications_.end() &&
                    it->second.id == id)
                {
                    pending_activity_notifications_.erase(it);
                }
            }

            delivered.set_value();
        };

        // Nothing to wait for: delivered by the calling thread, which returns
        // once it was delivered, just like deliver_activity_notification().
        if (!slot.asynchronous)
        {
            HPX_ASSERT(!slot.predecessor.valid() && !after.valid());
            deliver();
            return;
        }

        std::vector<hpx::shared_future<void>> predecessors;
        if (slot.predecessor.valid())
        {
            predecessors.push_back(HPX_MOVE(slot.predecessor));
        }
        if (after.valid() && !after.is_ready())
        {
            // after is the delivery of an initial notification to a lifecycle
            // observer, which may be remote. Once tidy() started, that one
            // may never answer anymore (fire_activity_event() stops waiting
            // for remote activity agents then, for the same reason), and
            // waiting for it would hold up the teardown, see tidy().
            predecessors.push_back(
                hpx::when_any(HPX_MOVE(after), teardown_started_)
                    .then(hpx::launch::sync, [](auto&&) {})
                    .share());
        }

        // On a thread of its own: delivering may wait for the activity
        // agents, which must not hold up the caller, nor the thread that
        // completes a predecessor.
        if (predecessors.empty())
        {
            complete_waiters(HPX_MOVE(deliver));
        }
        else
        {
            hpx::when_all(HPX_MOVE(predecessors))
                .then(hpx::launch::sync,
                    [deliver = HPX_MOVE(deliver)](auto&&) mutable {
                        complete_waiters(HPX_MOVE(deliver));
                    });
        }
    }

    hpx::future<void> supervision_manager::fire_activity_event(
        hpx::id_type const& agent, activity_notification notification)
    {
        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            // check again if the agent is still registered as an activity
            // observer
            if (std::ranges::find(activity_observers_, agent,
                    &observer_entry::agent) == activity_observers_.end())
            {
                return hpx::make_ready_future();
            }
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                // Once tidy() has started (and while the runtime is shutting
                // down), a remote agent's locality may be gone already and its
                // reply may never arrive. Drop a remote agent instead of
                // blocking shutdown on it. A remote agent on a locality that is
                // still alive also stops receiving notifications, including the
                // last_observer_unregistered ones for the targets tidy()
                // removes: they are dropped once teardown has started, so
                // nothing should rely on them at shutdown. A local agent is
                // always waited for: it cannot become unreachable, and its
                // callback has to complete before
                // deliver_activity_notification() returns.
                std::uint32_t const agent_locality =
                    naming::get_locality_id_from_gid(agent.get_gid());
                bool const remote = agent_locality != agas::get_locality_id();
                bool const unreachable =
                    parcelset::locality_was_disconnected(agent_locality) ||
                    (remote &&
                        (tearing_down_.load(std::memory_order_acquire) ||
                            hpx::is_stopped_or_shutting_down()));

                bool erase_agent = true;
                if (!unreachable)
                {
                    using action_type =
                        activity_agent_component::invoke_if_active_action;
                    hpx::future<bool> keep_registered =
                        hpx::async(hpx::launch::task, action_type(), agent,
                            HPX_MOVE(notification));

                    // wait in slices, so that a reply that never comes (the
                    // agent's locality left) doesn't block teardown. Only a
                    // remote agent can become unreachable; a local callback
                    // must still complete before this returns, as promised by
                    // deliver_activity_notification().
                    while (keep_registered.wait_for(std::chrono::milliseconds(
                               100)) != hpx::future_status::ready)
                    {
                        if (parcelset::locality_was_disconnected(
                                agent_locality) ||
                            (remote &&
                                (tearing_down_.load(
                                     std::memory_order_acquire) ||
                                    hpx::is_stopped_or_shutting_down())))
                        {
                            break;    // drop the agent, see above
                        }
                    }
                    erase_agent =
                        !keep_registered.is_ready() || !keep_registered.get();
                }

                if (erase_agent)
                {
                    std::unique_lock<hpx::spinlock> l(mtx_);
                    std::erase_if(activity_observers_,
                        [&agent](observer_entry const& entry) {
                            return entry.agent == agent;
                        });
                }
                return hpx::make_ready_future();
            },
            [&](std::exception_ptr const& e) {
                return hpx::make_exceptional_future<void>(e);
            });
    }

    hpx::id_type supervision_manager::register_activity_observer(
        hpx::id_type const& agent, std::uint64_t const epoch_filter)
    {
        // Registration-time replay: snapshot every currently-tracked target
        // (the same has-ever-published-via-states_/has-observers-via-
        // observers_ predicate that governs activated_at_ above) and install
        // `agent` into activity_observers_ inside the same critical section, so
        // no live transition recorded concurrently by publish_event()/
        // register_observer()/unregister_observer()/fire_event() can be missed
        // or delivered twice to `agent`. Each of those call sites mutates its
        // tracked state (states_/observers_/activated_at_) and snapshots
        // activity_observers_ (the set that will receive its live notification,
        // see deliver_activity_notification()) within one single mtx_ critical
        // section of its own. Since this call's snapshot-and-install below is
        // likewise a single critical section on the same mtx_, the two are
        // strictly ordered relative to each other: if the other call's critical
        // section runs first, its activity_observers_ snapshot cannot yet
        // include `agent` (installed only below), but the mutated state it just
        // recorded is already visible to the snapshot below, which replays it
        // as already_active; if this call's critical section runs first,
        // `agent` is already installed by the time the other call takes its
        // activity_observers_ snapshot, so it receives that live notification
        // instead, while the snapshot below - running before that mutation -
        // does not also replay it.
        std::vector<activity_notification> replay;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            // A locality that is leaving does not start waiting for a new
            // observer (see refuse_new_observers()).
            if (refusing_observers_.load(std::memory_order_acquire))
            {
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::service_unavailable,
                    "supervision_manager::register_activity_observer",
                    "locality {} does not accept new observers anymore: it "
                    "is leaving (hpx::supervision::finalize() was called)",
                    agas::get_locality_id());
            }

            // Union of states_ and observers_ keys: a target counts as tracked
            // if it has ever published an event (states_ entry exists) or
            // currently has at least one per-target observer (observers_ entry
            // exists; unregister_observer_target() never leaves an empty entry
            // behind, see there). Deliberately not a merged reference count:
            // either signal on its own is sufficient.
            std::map<hpx::id_type, std::uint64_t> tracked;
            for (auto const& [target, state] : states_)
            {
                tracked.emplace(target, state.epoch);
            }

            for (auto const& key : observers_ | std::views::keys)
            {
                hpx::id_type const& target = key;
                if (auto const states_it = states_.find(target);
                    states_it != states_.end())
                {
                    tracked.try_emplace(target, states_it->second.epoch);
                }
                else
                {
                    tracked.try_emplace(target, 0);
                }
            }

            replay.reserve(tracked.size());
            for (auto const& [target, epoch] : tracked)
            {
                // Same epoch-filter semantics as
                // deliver_activity_notification(): a filter engaged to a
                // specific epoch skips any target whose (current) epoch does
                // not match, including here at replay time.
                if (epoch_filter != static_cast<std::uint64_t>(-1) &&
                    epoch_filter != epoch)
                {
                    continue;
                }

                // event_time reflects the target's original activation time
                // (see activated_at_ above), not the time of this registration,
                // per activity_notification::event_time.
                auto const activated_it = activated_at_.find(target);
                auto const event_time = activated_it != activated_at_.end() ?
                    activated_it->second :
                    std::chrono::steady_clock::now();

                replay.push_back(activity_notification{.actor = target,
                    .state = activity_state::active,
                    .transition = activity_transition::already_active,
                    .event_time = event_time,
                    .epoch = epoch});
            }

            activity_observers_.push_back(
                observer_entry{.agent = agent, .epoch_filter = epoch_filter});
        }

        // Deliver the replay outside mtx_, mirroring register_observer()'s
        // delivery of its own initial notification: fire_activity_event()
        // re-checks that `agent` is still registered before invoking it, so
        // this remains safe even if `agent` is concurrently unregistered.
        for (auto const& notification : replay)
        {
            hpx::detail::try_catch_exception_ptr(
                [&]() { fire_activity_event(agent, notification).get(); },
                [&](std::exception_ptr const&) {
                    // Best effort, mirroring deliver_activity_notification(): one
                    // replay delivery failing must not prevent delivery of the
                    // remaining replay notifications, nor this registration call
                    // from returning.
                });
        }

        return agent;
    }

    void supervision_manager::unregister_activity_observer(
        hpx::id_type const& observer_handle)
    {
        {
            using unique_lock = std::unique_lock<hpx::spinlock>;

            unique_lock l(mtx_);
            util::ignore_while_checking<unique_lock> il(&l);

            // Remove the matching entry from activity_observers_, if any; a
            // handle returned by register_observer() (found in agents_) or one
            // never returned by either API is rejected below.
            std::size_t const removed = std::erase_if(activity_observers_,
                [&observer_handle](observer_entry const& entry) {
                    return entry.agent == observer_handle;
                });

            if (removed == 0)
            {
                if (agents_.contains(observer_handle))
                {
                    // observer_handle is valid, but was returned by
                    // register_observer(), not
                    // register_activity_observer(): reject it rather than
                    // silently treating it as a no-op.
                    l.unlock();

                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "supervision_manager::unregister_activity_observer",
                        "observer_handle was returned by "
                        "register_observer(), "
                        "not register_activity_observer()");
                }

                // observer_handle was never returned by either registration
                // API.
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "supervision_manager::unregister_activity_observer",
                    "observer_handle does not represent a handle "
                    "previously "
                    "returned by register_activity_observer()");
            }
        }

        // A delivery that was already in flight for this agent may still be
        // running (see fire_activity_event()); deactivate_and_wait fences such
        // deliveries and drains any callback that had already begun before this
        // call returns, mirroring unregister_observer() above.
        using action_type =
            activity_agent_component::deactivate_and_wait_action;
        hpx::async(hpx::launch::task, action_type(), observer_handle).get();
    }

    lifecycle_state supervision_manager::query_state(hpx::id_type const& target)
    {
        {
            std::scoped_lock<hpx::spinlock> l(mtx_);
            if (auto const it = states_.find(target); it != states_.end())
            {
                return it->second;
            }
        }

        // No event has ever been recorded for this target: the returned
        // (default) state may be stale, e.g. because the corresponding
        // publication has not yet been observed on this locality.
        return {.actor = target,
            .timestamp = std::chrono::steady_clock::now(),
            .ec = hpx::error_code(hpx::error::stale_state,
                "no locally recorded lifecycle state is available for the "
                "requested target, the returned state may be stale",
                hpx::throwmode::lightweight)};
    }

    hpx::future<lifecycle_state> supervision_manager::await_terminal(
        hpx::id_type const& target, std::uint64_t const epoch,
        std::chrono::steady_clock::duration const timeout)
    {
        sweep_expired_waiters();

        std::unique_lock<hpx::spinlock> l(mtx_);
        auto const it = states_.find(target);
        bool const has_state = it != states_.end();
        if (has_state && it->second.epoch == epoch &&
            is_terminal(it->second.last_event))
        {
            lifecycle_state st = it->second;
            l.unlock();
            return hpx::make_ready_future(st);
        }

        if (has_state && it->second.epoch > epoch)
        {
            auto const previous_epoch = it->second.epoch;

            // the caller is asking about an epoch that has already been
            // superseded; a waiter registered under the stale epoch would only
            // ever be drained by a *future* epoch transition, so fail fast
            // instead of hanging indefinitely
            l.unlock();

            return hpx::make_exceptional_future<lifecycle_state>(
                HPX_GET_EXCEPTION(hpx::error::stale_state,
                    "supervision_manager::await_terminal",
                    hpx::util::format(
                        "invoking await_terminal() for target {} is invalid: "
                        "epoch has advanced to {} beyond the requested epoch "
                        "{}",
                        target, previous_epoch, epoch)));
        }

        if (waiters_closed_)
        {
            // cancel_all_waiters() already drained waiters_ for shutdown, a
            // waiter registered now would never be resolved before the
            // destructor runs
            l.unlock();

            return hpx::make_exceptional_future<lifecycle_state>(
                HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    "supervision_manager::await_terminal",
                    hpx::util::format(
                        "invoking await_terminal() for target {} is invalid: "
                        "the runtime is shutting down",
                        target)));
        }

        // std::chrono::steady_clock::duration::max() (the default) defers to
        // this locality's failure-detection timeout, which also bounds how
        // long an abandoned waiter (dropped future, or target that never
        // publishes another event) can remain in waiters_ before
        // sweep_expired_waiters() erases it; any other value overrides the
        // deadline for this call only.
        auto const effective_timeout =
            (timeout == (std::chrono::steady_clock::duration::max) ()) ?
            to_steady_duration(
                hpx::supervision::get_failure_detection_timeout()) :
            timeout;
        auto const now = std::chrono::steady_clock::now();
        constexpr auto no_deadline =
            (std::chrono::steady_clock::time_point::max) ();

        // avoid overflowing the time_point for very large timeouts
        auto const deadline = effective_timeout >= no_deadline - now ?
            no_deadline :
            now + effective_timeout;
        hpx::promise<lifecycle_state> p;
        auto f = p.get_future();

        waiters_[waiter_key{.target = target, .epoch = epoch}].push_back(
            waiter_entry{.promise = HPX_MOVE(p), .deadline = deadline});
        earliest_deadline_ = (std::min) (earliest_deadline_, deadline);

        // guarantee this waiter is swept at or after its deadline even if this
        // locality never sees another await_terminal()/publish_event() call for
        // target
        arm_sweep_timer_locked(HPX_MOVE(l));

        return f;
    }

    dispatch_outcome supervision_manager::check_admission(
        hpx::id_type const& target, std::uint64_t const epoch) const noexcept
    {
        std::scoped_lock<hpx::spinlock> l(mtx_);

        auto const it = states_.find(target);
        if (it == states_.end())
        {
            return dispatch_outcome::admitted;
        }

        // An epoch older than the current one has been superseded, whether or
        // not it latched a terminal event. This matches publish_event(), which
        // rejects such an epoch as stale.
        auto const& state = it->second;
        if (epoch < state.epoch ||
            (epoch == state.epoch && is_terminal(state.last_event)))
        {
            return dispatch_outcome::rejected_fenced;
        }
        return dispatch_outcome::admitted;
    }

    ///////////////////////////////////////////////////////////////////////////
    void supervision_manager::register_server_instance(
        char const* service_name, std::uint32_t locality_id, error_code& ec)
    {
        // set locality_id for this component
        if (locality_id == naming::invalid_locality_id)
        {
            locality_id = agas::get_locality_id();
        }

        this->base_type::set_locality_id(locality_id);

        // now register this supervision instance with AGAS
        std::string instance_name =
            hpx::util::format(supervision::service_name, locality_id);
        instance_name += service_name;
        instance_name += supervision::server::supervision_manager_name;

        auto const gid = get_unmanaged_id().get_gid();
        naming::address const manager_address(agas::get_locality(),
            components::get_component_type<
                supervision::server::supervision_manager>(),
            this);
        agas::bind_gid_local(gid, manager_address, ec);
        if (ec)
            return;

        instance_name_ = HPX_MOVE(instance_name);

        // register a gid (not the id) to avoid AGAS holding a reference to this
        // component
        agas::register_name(launch::sync, instance_name_, gid, ec);
    }

    void supervision_manager::unregister_server_instance(error_code& ec) const
    {
        if (!instance_name_.empty())
        {
            agas::unregister_name(launch::sync, instance_name_, ec);
            instance_name_.clear();
        }
    }

    void supervision_manager::refuse_new_observers(bool const refuse) noexcept
    {
        // Under mtx_, so that a registration either completed before or sees
        // the flag.
        std::scoped_lock<hpx::spinlock> l(mtx_);
        refusing_observers_.store(refuse, std::memory_order_release);
    }

    // Unconditionally clears all locally tracked state by snapshotting every
    // target currently present in states_ or observers_ under mtx_ (a target is
    // considered tracked if it has ever published an event, i.e. has a states_
    // entry, or currently has at least one per-target observer registered via
    // register_observer, i.e. has an observers_ entry), releasing the lock, and
    // calling remove_target() for each unique target in turn. This reuses
    // remove_target()'s existing per-target teardown (waiter invalidation,
    // activity-observer notifications, agent/state cleanup) rather than
    // duplicating that logic here. If both maps are empty at snapshot time,
    // this is a no-op.
    //
    // This is meant for teardown of this locality's supervision state at
    // shutdown. pre_main() registers tidy_supervision() as a pre-shutdown
    // function so that every locality runs it when the application is actually
    // going away; post_main() is not usable for this, as it also runs on worker
    // localities right after their empty hpx_main returns.
    //
    // Once called, tearing_down_ stays set: remote activity agents are no
    // longer waited for or notified, even if tidy() was called while the
    // runtime was still running (as tests do). Keeping the flag set also means
    // repeated or overlapping calls need no special handling. Activity
    // notifications still waiting for the delivery of an initial notification
    // to a lifecycle observer stop waiting for it as well, see
    // deliver_activity_notification_in_order().
    void supervision_manager::tidy()
    {
        // Lets activity notifications stop waiting for initial notifications,
        // see deliver_activity_notification_in_order(). Only the first call
        // makes the future ready.
        if (!tearing_down_.exchange(true, std::memory_order_acq_rel))
        {
            teardown_started_promise_.set_value();
        }

        std::vector<hpx::id_type> targets;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);
            targets.reserve(states_.size() + observers_.size());

            for (auto const& target : states_ | std::views::keys)
            {
                targets.push_back(target);
            }
            for (auto const& target : observers_ | std::views::keys)
            {
                targets.push_back(target);
            }
        }

        std::ranges::sort(targets);
        targets.erase(std::ranges::unique(targets).begin(), targets.end());

        std::ranges::for_each(targets,
            [&](hpx::id_type const& target) { remove_target(target); });

        // Wait for the activity notifications that are delivered
        // asynchronously (see reserve_activity_notification_locked()),
        // including those remove_target() reserved above, so that the
        // callbacks of local activity agents have returned once this returns,
        // as they have for the notifications delivered synchronously. Their
        // waits end: initial notifications are no longer waited for (see
        // deliver_activity_notification_in_order()), nor are remote activity
        // agents (see fire_activity_event()).
        std::vector<hpx::shared_future<void>> pending;
        {
            std::unique_lock<hpx::spinlock> l(mtx_);
            pending.reserve(pending_activity_notifications_.size());
            for (auto const& entry :
                pending_activity_notifications_ | std::views::values)
            {
                pending.push_back(entry.delivered);
            }
        }
        hpx::wait_all(pending);
    }

    // Drains every waiter still pending in waiters_ (all targets, all epochs)
    // under mtx_ and closes waiters_ for good, then invalidates the drained
    // promises after releasing the lock. tidy() is not sufficient for this, as
    // it only reaches targets present in states_ or observers_. Registered as
    // a pre-shutdown function (see pre_main()): a waiter left in waiters_
    // until the destructor runs would have its promise broken at a point
    // where the runtime is no longer active, and any continuation attached
    // with hpx::launch::async would fail to register its thread.
    //
    // Other paths extracting waiters under mtx_ and resolving them after
    // releasing it (publish_event(), remove_target() and the
    // opportunistic sweeps) are not waited for here: they all run on HPX
    // threads, and the runtime stops only after all HPX threads have finished,
    // so whatever they extracted is resolved while registering a thread still
    // works. sweep_timer_callback() is waited for anyway (see below), which
    // keeps "no waiter is pending once this returns" true.
    void supervision_manager::cancel_all_waiters()
    {
        std::map<waiter_key, waiters_t> waiters;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            waiters_closed_ = true;
            waiters = HPX_MOVE(waiters_);
            waiters_.clear();
            earliest_deadline_ =
                (std::chrono::steady_clock::time_point::max) ();

            // A sweep_timer_callback() invocation already in flight may have
            // drained expired waiters before they could be moved out above,
            // and resolves them only after releasing mtx_. Wait for it, so
            // that no waiter is still pending once this function returns.
            while (callbacks_in_flight_ > 0)
            {
                shutdown_cv_.wait(l);
            }
        }

        for (auto& [key, entries] : waiters)
        {
            auto exception = HPX_GET_EXCEPTION(hpx::error::invalid_status,
                "supervision_manager::cancel_all_waiters",
                hpx::util::format(
                    "await_terminal() waiter for target {} at epoch {} was "
                    "invalidated: the runtime is shutting down",
                    key.target, key.epoch));

            for (auto& [promise, _] : entries)
            {
                promise.set_exception(exception);
            }
        }
    }

    void supervision_manager::start_shutdown(bool const removed) noexcept
    {
        // Relaxed for removed_: it publishes no other data, and the shutdown
        // functions that read it run after this call on the same thread, see
        // runtime_support::shutdown().
        if (removed)
        {
            removed_.store(true, std::memory_order_relaxed);
        }
        shutdown_started_.store(true, std::memory_order_release);
    }

    bool supervision_manager::is_shutting_down() const noexcept
    {
        return shutdown_started_.load(std::memory_order_acquire);
    }

    bool supervision_manager::was_removed() const noexcept
    {
        // Relaxed, see start_shutdown().
        return removed_.load(std::memory_order_relaxed);
    }
}    // namespace hpx::supervision::server
