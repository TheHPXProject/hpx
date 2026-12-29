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
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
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

    // Runs f on a new thread: f may run continuations inline, which may
    // block, and must not hold up the caller (for instance the thread that
    // publishes an event). f runs whatever fails here: if no thread can be
    // made, or there is no memory for it, it runs on the calling thread.
    // The callers rely on it, they may have counted f's work as in flight
    // (see callbacks_in_flight_).
    template <typename F>
    void run_on_new_thread(F&& f)
    {
        // Shared, as f is still needed if post() fails.
        std::shared_ptr<std::decay_t<F>> shared;
        try
        {
            shared = std::make_shared<std::decay_t<F>>(HPX_FORWARD(F, f));
        }
        catch (...)
        {
            // make_shared allocates before it moves f there, so f is still
            // whole
            f();
            return;
        }

        try
        {
            hpx::post([shared]() { (*shared)(); });
        }
        catch (...)
        {
            (*shared)();
        }
    }

    // Logs a failure that nobody is left to report it to (the sweep timer's
    // callback, a waiter's thread). Logging itself may fail, for instance
    // without memory: that is dropped, the callers must not throw.
    void log_waiter_failure(
        char const* what, std::exception_ptr const& e) noexcept
    {
        try
        {
            LRT_(warning).format("supervision_manager: {} failed: {}", what,
                hpx::get_error_what(e));
        }
        catch (...)    // NOLINT(bugprone-empty-catch)
        {
        }
    }

    // The exception for an await_terminal() waiter that ends without its
    // epoch having latched a terminal event. If there is no memory for the
    // message, the waiter gets that error instead.
    template <typename... Ts>
    std::exception_ptr waiter_error(hpx::error const code, char const* function,
        std::string_view const format, Ts const&... ts) noexcept
    {
        try
        {
            return HPX_GET_EXCEPTION(
                code, function, hpx::util::format(format, ts...));
        }
        catch (...)
        {
            return std::current_exception();
        }
    }

    // Completes await_terminal() waiters (taken out of waiters_, see
    // drain_waiters_locked()), each on a thread of its own, with what
    // result(key) returns for their (target, epoch): the terminal state or an
    // exception. Setting a promise runs the continuations attached to its
    // future inline, and those may block, for instance until a call returns
    // that completes only once the target is fenced. Completing all waiters
    // one after the other on the same thread would hold up the remaining
    // ones, among them the failure detector's own grace window waits for the
    // same target, and with them the fencing the blocked continuation waits
    // for.
    //
    // on_completed (if given) is called for each waiter whatever fails, also
    // if setting its promise throws (that is logged), and such a failure
    // doesn't hold up the other waiters: the caller may count the waiters as
    // in flight until then (see callbacks_in_flight_), and shutdown waits for
    // them. A waiter whose thread can't be made is completed by the calling
    // thread, and a continuation of it that blocks holds up the waiters after
    // it: the callers that must not be held up (a publication, a sweep) call
    // this on a thread of its own.
    template <typename Waiters, typename Result>
    void complete_waiters(Waiters waiters, Result const& result,
        hpx::function<void()> const& on_completed = {})
    {
        for (auto& [key, entries] : waiters)
        {
            // computed here, so that result may refer to the caller's data
            auto const value = result(key);
            for (auto& entry : entries)
            {
                // (capturing on_completed doesn't allocate for the callbacks
                // used here, they hold a pointer at most)
                run_on_new_thread([promise = HPX_MOVE(entry.promise), value,
                                      on_completed]() mutable {
                    try
                    {
                        if constexpr (std::is_same_v<
                                          std::decay_t<decltype(value)>,
                                          std::exception_ptr>)
                        {
                            promise.set_exception(value);
                        }
                        else
                        {
                            promise.set_value(value);
                        }
                    }
                    catch (...)
                    {
                        log_waiter_failure("completing an await_terminal() "
                                           "waiter",
                            std::current_exception());
                    }
                    if (on_completed)
                    {
                        on_completed();
                    }
                });
            }
        }
    }

    // how many waiters there are in total, over all (target, epoch)
    template <typename Waiters>
    std::size_t count_waiters(Waiters const& waiters) noexcept
    {
        std::size_t count = 0;
        for (auto const& entries : waiters | std::views::values)
        {
            count += entries.size();
        }
        return count;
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

        // The notification of the event a target's state records.
        lifecycle_event_notification to_notification(
            lifecycle_state const& state)
        {
            return {.actor = state.actor,
                .event = state.last_event,
                .event_time = state.timestamp,
                .event_sequence_number = state.event_sequence_number,
                .epoch = state.epoch,
                .ec = state.ec};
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
            std::unique_lock<hpx::spinlock> timer_l(sweep_timer_mtx_);
            [[maybe_unused]] util::ignore_while_checking const ignore(&timer_l);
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

    supervision_manager::waiters_t supervision_manager::drain_waiters_locked(
        std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
        std::uint64_t const first_epoch, std::uint64_t const last_epoch)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        waiters_t drained;
        auto it = waiters_.lower_bound(
            waiter_key{.target = target, .epoch = first_epoch});
        auto const end = waiters_.upper_bound(
            waiter_key{.target = target, .epoch = last_epoch});
        while (it != end)
        {
            // moving the node doesn't allocate
            drained.insert(waiters_.extract(it++));
        }

        // the waiters taken out may have held the earliest deadline
        if (!drained.empty())
        {
            recompute_earliest_deadline_locked(l);
        }
        return drained;
    }

    void supervision_manager::recompute_earliest_deadline_locked(
        std::unique_lock<hpx::spinlock>& l)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        auto next_deadline = (std::chrono::steady_clock::time_point::max) ();
        for (auto const& entries : waiters_ | std::views::values)
        {
            for (auto const& [_, deadline] : entries)
            {
                next_deadline = (std::min) (next_deadline, deadline);
            }
        }
        earliest_deadline_ = next_deadline;
    }

    supervision_manager::waiters_t
    supervision_manager::drain_expired_waiters_locked(
        std::unique_lock<hpx::spinlock>& l,
        std::chrono::steady_clock::time_point const now)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        waiters_t expired;
        auto next_deadline = (std::chrono::steady_clock::time_point::max) ();
        auto const is_expired = [now](waiter_entry const& entry) {
            return entry.deadline <= now;
        };

        // First make room for the waiters of every (target, epoch) that
        // expired only in part, before any waiter is moved: if an allocation
        // fails, no promise has been taken out yet (and none is destroyed
        // under mtx_).
        for (auto& [key, entries] : waiters_)
        {
            auto const count = static_cast<std::size_t>(
                std::ranges::count_if(entries, is_expired));
            if (count != 0 && count != entries.size())
            {
                expired[key].reserve(count);
            }
        }

        // Then take them out, which doesn't allocate anymore.
        for (auto it = waiters_.begin(); it != waiters_.end(); /**/)
        {
            auto& entries = it->second;
            if (auto const taken = expired.find(it->first);
                taken != expired.end())
            {
                // expired in part (a moved waiter keeps its deadline)
                for (waiter_entry& entry : entries)
                {
                    if (is_expired(entry))
                    {
                        taken->second.push_back(HPX_MOVE(entry));
                    }
                }
                std::erase_if(entries, is_expired);
            }
            else if (std::ranges::all_of(entries, is_expired))
            {
                // all waiters of the (target, epoch) expired: move the node
                expired.insert(waiters_.extract(it++));
                continue;
            }

            // the waiters that survive the sweep: fold their deadlines into
            // earliest_deadline_ right away instead of scanning waiters_
            // again afterwards
            for (waiter_entry const& entry : entries)
            {
                next_deadline = (std::min) (next_deadline, entry.deadline);
            }
            ++it;
        }

        earliest_deadline_ = next_deadline;
        return expired;
    }

    void supervision_manager::complete_expired_waiters(
        waiters_t waiters, hpx::function<void()> const& on_completed)
    {
        complete_waiters(
            HPX_MOVE(waiters),
            [](waiter_key const& w) {
                return waiter_error(hpx::error::future_cancelled,
                    "supervision_manager::complete_expired_waiters",
                    "await_terminal() waiter for target {} at epoch {} was "
                    "invalidated: it timed out before the target reached a "
                    "terminal event under that epoch or the epoch was "
                    "superseded",
                    w.target, w.epoch);
            },
            on_completed);
    }

    void supervision_manager::callback_finished()
    {
        std::unique_lock<hpx::spinlock> l(mtx_);
        if (--callbacks_in_flight_ == 0 && (shutting_down_ || waiters_closed_))
        {
            shutdown_cv_.notify_all(HPX_MOVE(l));
        }
    }

    // Opportunistic, lazy cleanup for abandoned await_terminal() waiters:
    // called from both await_terminal() and publish_event() so that waiters
    // never reached by the exact-epoch or epoch-supersession drain paths (e.g.
    // because the caller dropped the returned future, or the target never
    // publishes another event) are swept as a fast path, ahead of the next
    // sweep_timer_ firing.
    void supervision_manager::sweep_expired_waiters()
    {
        waiters_t expired;
        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            // No outstanding waiter can have expired yet: skip the scan of
            // waiters_ entirely.
            auto const now = std::chrono::steady_clock::now();
            if (earliest_deadline_ > now)
            {
                return;
            }

            expired = drain_expired_waiters_locked(l, now);
        }

        // on a thread of its own, see apply_event()
        if (!expired.empty())
        {
            run_on_new_thread([expired = HPX_MOVE(expired)]() mutable {
                complete_expired_waiters(HPX_MOVE(expired));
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
            set_armed_deadline_locked(no_deadline);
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
        // (earliest_deadline_ is read here, under mtx_, not below, where
        // other threads may change it)
        auto const deadline = earliest_deadline_;
        set_armed_deadline_locked(deadline);
        auto const generation = armed_generation_;

        l.unlock();

        // Whether armed_deadline_ is still what this call recorded (another
        // call, or the timer's callback, may have recorded something else
        // since mtx_ was released, even the same deadline); with clear, it is
        // then also cleared, for a timer that ended up not armed after all.
        // Takes mtx_ after sweep_timer_mtx_, never the other way round.
        auto const still_armed_for_deadline = [&](bool const clear) {
            std::lock_guard<hpx::spinlock> relock(mtx_);
            if (armed_generation_ != generation)
            {
                return false;
            }
            if (clear)
            {
                set_armed_deadline_locked(no_deadline);
            }
            return true;
        };

        // If arming fails, the timer isn't armed for deadline: say so, or
        // every later call for a deadline at or after it would take the
        // timer for armed and leave it stopped.
        auto const disarm = hpx::experimental::scope_fail(
            [&]() { still_armed_for_deadline(true); });

        // This thread may have to wait for mtx_ and for the locks of
        // sweep_timer_ while it holds sweep_timer_mtx_. That is fine: they are
        // held only for a short time, and never while waiting for
        // sweep_timer_mtx_.
        std::unique_lock<hpx::spinlock> timer_l(sweep_timer_mtx_);
        [[maybe_unused]] util::ignore_while_checking const ignore(&timer_l);

        // A concurrent call may have recorded an earlier deadline (or the
        // timer may have fired and cleared it) since mtx_ was released: the
        // call or callback that recorded it arms the timer (if any waiters
        // remain), arming it here
        // for deadline could replace the earlier deadline with this later
        // one.
        if (!still_armed_for_deadline(false))
        {
            return;
        }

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

        // re-arm timer to new earliest deadline; a timer that refuses (it is
        // terminated at shutdown) isn't armed either
        auto const now = std::chrono::steady_clock::now();
        if (!sweep_timer_.start(deadline > now ?
                    deadline - now :
                    std::chrono::steady_clock::duration::zero()))
        {
            still_armed_for_deadline(true);
        }
    }

    // Guaranteed backstop for idle targets: unlike the opportunistic sweeps in
    // await_terminal()/publish_event(), this fires on its own once armed,
    // regardless of any further locality activity, so a waiter for a target
    // that never sees another call is still swept and invalidated at or after
    // its deadline.
    bool supervision_manager::sweep_timer_callback()
    {
        waiters_t expired;
        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            if (shutting_down_)
            {
                // The destructor has begun tearing this object down (and may
                // already be waiting on shutdown_cv_ for this invocation, had
                // it been counted): do not touch any other member.
                return false;
            }
            // the timer just fired, so it is no longer armed
            set_armed_deadline_locked(
                (std::chrono::steady_clock::time_point::max) ());

            // A failed drain takes nothing out of waiters_ (it allocates
            // before it moves any waiter): the timer is re-armed below all
            // the same, and as the remaining deadlines have passed, it fires
            // again right away and retries. The drain's error is logged, not
            // thrown: nothing catches an exception in the timer's thread, it
            // would terminate the process.
            std::exception_ptr drain_failed;
            try
            {
                expired = drain_expired_waiters_locked(
                    l, std::chrono::steady_clock::now());
            }
            catch (...)
            {
                drain_failed = std::current_exception();
            }

            // Count this callback and each drained waiter (they are completed
            // on threads of their own) until it is done, so that the
            // destructor and cancel_all_waiters() wait for them (this object
            // outlives them for the same reason).
            callbacks_in_flight_ += 1 + count_waiters(expired);

            // From here on the drained waiters are completed and this
            // callback ends whatever fails, also if re-arming the timer
            // throws, which may leave mtx_ held. (The callback holds a
            // pointer only: making an hpx::function of it doesn't allocate.)
            auto const finish = hpx::experimental::scope_exit([&]() {
                if (l.owns_lock())
                {
                    l.unlock();
                }
                if (drain_failed)
                {
                    log_waiter_failure(
                        "draining expired await_terminal() waiters (retried "
                        "from the sweep timer)",
                        drain_failed);
                }
                complete_expired_waiters(
                    HPX_MOVE(expired), [this] { callback_finished(); });
                callback_finished();
            });

            // re-arm for whatever waiters remain, so a target that stays idle
            // keeps being bounded without further locality activity (a
            // failure is logged as well: until the next await_terminal()
            // arms the timer again, publish_event() still sweeps)
            try
            {
                arm_sweep_timer_locked(HPX_MOVE(l));
            }
            catch (...)
            {
                if (l.owns_lock())
                {
                    l.unlock();
                }
                log_waiter_failure(
                    "re-arming the sweep timer", std::current_exception());
            }
        }

        return true;
    }

    supervision_manager::apply_event_outcome supervision_manager::apply_event(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch,
        delivery_mode& mode, registry_change change, std::uint64_t reservation,
        event_deliveries& batch,
        [[maybe_unused]] std::optional<std::uint64_t> probe_generation)
    {
        sweep_expired_waiters();

        // the waiters of an epoch this event supersedes, and those of the
        // epoch it latches a terminal event for
        waiters_t superseded;
        waiters_t reached;

        lifecycle_state state;
        std::optional<activity_slot> first_event;

        // see apply_event_outcome
        event previous_event = event::unknown;
        std::uint64_t previous_epoch = 0;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            // Reopening a shadow publishes the new generation under this lock.
            // Reject the old probe before it can change the replacement state.
            if (probe_generation &&
                parcelset::detail::locality_generation(
                    naming::get_locality_id_from_id(target)) !=
                    *probe_generation)
            {
                return {.result = publish_result::stale_epoch,
                    .notification = {},
                    .first_event = {}};
            }
#endif
            if (change == registry_change::mirror)
            {
                auto const owner = registry_owners_.find(target);
                if (owner == registry_owners_.end() ||
                    owner->second.generation != reservation)
                {
                    return {.result = publish_result::stale_epoch,
                        .notification = {},
                        .first_event = {}};
                }
            }
            if (change == registry_change::fence ||
                change == registry_change::deferred_fence)
            {
                auto const owner = registry_owners_.find(target);
                if (owner == registry_owners_.end() ||
                    owner->second.generation != reservation ||
                    owner->second.committed_epoch >= epoch ||
                    (change == registry_change::deferred_fence &&
                        owner->second.pending_fence != epoch))
                    return {.result = publish_result::stale_epoch,
                        .notification = {},
                        .first_event = {}};
                if (owner->second.count != 1)
                {
                    if (owner->second.pending_fence < epoch)
                        owner->second.pending_fence = epoch;
                    return {.result = publish_result::stale_epoch,
                        .notification = {},
                        .first_event = {}};
                }
                if (owner->second.pending_fence <= epoch)
                    owner->second.pending_fence.reset();
            }
            auto const it = states_.find(target);
            bool const had_state_before = it != states_.end();
            std::uint64_t const current_epoch =
                had_state_before ? it->second.epoch : 0;

            // the state this event replaces, see apply_event_outcome
            if (had_state_before)
            {
                previous_event = it->second.last_event;
                previous_epoch = current_epoch;
            }

            state = {.actor = target,
                .last_event = ev,
                .timestamp = std::chrono::steady_clock::now(),
                .event_sequence_number = 1,
                .epoch = epoch};

            if (!(had_state_before || observers_.contains(target)) ||
                epoch > current_epoch)
            {
                // A new epoch: the target was not tracked at all (its first
                // epoch may be 0 as well), or the caller advances past its
                // current epoch. A new epoch starts a fresh lifecycle,
                // whatever was recorded for the previous one, and has to
                // begin with event::started. This is checked before any
                // waiter is touched, so a rejected publication leaves
                // waiters_ alone.
                if (!is_valid_transition(event::unknown, ev))
                {
                    l.unlock();

                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "supervision_manager::apply_event",
                        "invalid lifecycle event transition: a new epoch must "
                        "begin with a started event");
                }

                if (epoch != 0)
                {
                    superseded = drain_waiters_locked(l, target, 0, epoch - 1);
                }
                states_.insert_or_assign(target, state);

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
            else if (epoch == current_epoch)
            {
                // Within the current epoch, subject to the terminal-state
                // latch and the lifecycle transitions. (A target that has
                // observers but no state yet is in epoch 0 here.)
                event const prev_event =
                    had_state_before ? it->second.last_event : event::unknown;

                // exactly-once completion: absorb a duplicate terminal event
                // without changing the state or notifying anybody again
                if (is_terminal(prev_event) && is_terminal(ev))
                {
                    return {.result = publish_result::already_terminal,
                        .notification = {},
                        .previous_event = previous_event,
                        .previous_epoch = previous_epoch,
                        .first_event = {}};
                }

                if (!is_valid_transition(prev_event, ev))
                {
                    l.unlock();

                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "supervision_manager::apply_event",
                        "invalid lifecycle event transition");
                }

                if (had_state_before)
                {
                    state.event_sequence_number =
                        it->second.event_sequence_number + 1;
                    it->second = state;
                }
                else
                {
                    states_.emplace(target, state);
                }
            }
            else
            {
                // stale/out-of-order publication for an epoch that has already
                // been superseded: reject without mutating state or notifying
                // observers
                return {.result = publish_result::stale_epoch,
                    .notification = {},
                    .previous_event = previous_event,
                    .previous_epoch = previous_epoch,
                    .first_event = {}};
            }

            // The first mirrored state belongs to this reservation even if
            // registering an observer already activated the target.
            if (change == registry_change::mirror &&
                (!had_state_before || epoch > current_epoch))
            {
                auto owner = registry_owners_.find(target);
                if (owner != registry_owners_.end() &&
                    (!had_state_before ||
                        owner->second.rollback_cleanup_epoch == current_epoch))
                    owner->second.rollback_cleanup_epoch = epoch;
            }

            if (is_terminal(ev))
            {
                reached = drain_waiters_locked(l, target, epoch, epoch);
            }

            // The first event of a target activates it: record the time for
            // the replay of register_activity_observer() (a target activated
            // by register_observer() keeps that earlier time), and reserve
            // the first_event notification if the caller delivers it.
            bool const fence = change == registry_change::deferred_fence;
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            if ((fence || change == registry_change::fence) &&
                naming::is_locality(target) &&
                naming::get_locality_id_from_id(target) !=
                    agas::get_locality_id())
                batch.loss_generation = parcelset::detail::locality_generation(
                    naming::get_locality_id_from_id(target));
#endif
            if (fence)
                registry_owners_.erase(target);

            if (mode != delivery_mode::none)
            {
                bool const changes_state = had_state_before &&
                    (previous_event != ev || previous_epoch != epoch);
                // Queue a deferred fence and subsequent events in order.
                // State-changing heartbeats and ordinary nonterminal updates
                // also join earlier background deliveries for this target.
                if (fence || background_delivery_pending_locked(target, true) ||
                    (mode == delivery_mode::heartbeat && changes_state) ||
                    (mode == delivery_mode::wait && had_state_before &&
                        !is_terminal(ev) &&
                        background_delivery_pending_locked(target)))
                    mode = delivery_mode::background;
                prepare_deliveries_locked(
                    target, to_notification(state), mode, fence, batch);
            }
            if (!had_state_before)
            {
                activated_at_.try_emplace(target, state.timestamp);

                if (mode != delivery_mode::none)
                {
                    // A heartbeat waits for nobody, not even for the
                    // activity observers. Neither does an event published
                    // in the background.
                    first_event = reserve_activity_notification_locked(l,
                        activity_notification{.actor = target,
                            .state = activity_state::active,
                            .transition = activity_transition::first_event,
                            .event_time = state.timestamp,
                            .epoch = epoch},
                        mode != delivery_mode::wait);
                }
            }
        }

        // Completed from a thread of their own, which starts the thread of
        // each waiter: if one of those can't be made, its waiter is completed
        // there, not by the publisher (see complete_waiters()).
        if (!superseded.empty() || !reached.empty())
        {
            run_on_new_thread([epoch, state, superseded = HPX_MOVE(superseded),
                                  reached = HPX_MOVE(reached)]() mutable {
                complete_waiters(
                    HPX_MOVE(superseded), [epoch](waiter_key const& w) {
                        return waiter_error(hpx::error::stale_state,
                            "supervision_manager::apply_event",
                            "await_terminal() waiter for target {} was "
                            "invalidated: epoch advanced to {} before the "
                            "awaited epoch {} reached a terminal event",
                            w.target, epoch, w.epoch);
                    });
                complete_waiters(HPX_MOVE(reached),
                    [&state](waiter_key const&) { return state; });
            });
        }

        return {.result = publish_result::applied,
            .notification = to_notification(state),
            .previous_event = previous_event,
            .previous_epoch = previous_epoch,
            .first_event = HPX_MOVE(first_event)};
    }

    publish_result supervision_manager::publish_event(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch)
    {
        return publish_registry_event(target, ev, epoch, 0);
    }

    publish_result supervision_manager::publish_registry_event(
        hpx::id_type const& target, event ev, std::uint64_t epoch,
        std::uint64_t reservation)
    {
        return publish_and_notify(target, ev, epoch, delivery_mode::wait,
            reservation ? registry_change::mirror : registry_change::none,
            reservation)
            .result;
    }

    publish_result supervision_manager::publish_event_in_background(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch)
    {
        return publish_and_notify(target, ev, epoch, delivery_mode::background)
            .result;
    }

    supervision_manager::tracked_publication
    supervision_manager::publish_event_tracked(hpx::id_type const& target,
        event const ev, std::uint64_t const epoch, bool const overtake,
        std::uint64_t reservation,
        std::optional<std::uint64_t> probe_generation)
    {
        // the agents can drop what was overtaken only for a terminal event
        HPX_ASSERT(!overtake || is_terminal(ev));
        return publish_and_notify(target, ev, epoch,
            overtake ? delivery_mode::overtaking : delivery_mode::background,
            reservation ? registry_change::mirror : registry_change::none,
            reservation, probe_generation);
    }

    publish_result supervision_manager::publish_heartbeat(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch,
        std::uint64_t reservation)
    {
        // Skipping an observer is safe only for an event that is published
        // again soon, a terminal event is published once.
        HPX_ASSERT(!is_terminal(ev));
        return publish_and_notify(target, ev, epoch, delivery_mode::heartbeat,
            reservation ? registry_change::mirror : registry_change::none,
            reservation)
            .result;
    }

    bool supervision_manager::background_delivery_pending_locked(
        hpx::id_type const& target, bool fence_only) const
    {
        for (auto it = outstanding_deliveries_.lower_bound(
                 std::make_pair(target, static_cast<std::uint32_t>(0)));
            it != outstanding_deliveries_.end() && it->first.first == target;
            ++it)
        {
            if ((!fence_only || it->second.follows_fence) &&
                in_progress(it->second.background))
            {
                return true;
            }
        }
        return false;
    }

    supervision_manager::tracked_publication
    supervision_manager::publish_and_notify(hpx::id_type const& target,
        event const ev, std::uint64_t const epoch, delivery_mode mode,
        registry_change change, std::uint64_t reservation,
        std::optional<std::uint64_t> probe_generation)
    {
        // see ordered_publications_mtx_
        std::unique_lock<hpx::mutex> ordered(
            ordered_publications_mtx_, std::defer_lock);
        if (mode != delivery_mode::none)
        {
            ordered.lock();
        }

        event_deliveries batch;
        auto [result, notification, previous_event, previous_epoch,
            first_event] = apply_event(target, ev, epoch, mode, change,
            reservation, batch, probe_generation);
        if (result != publish_result::applied)
            return {.result = result, .delivered = {}};

        // now fire event for all observers of this target
        auto const log_failure =
            [target, sequence = notification.event_sequence_number](
                hpx::future<void>&& f) {
                hpx::detail::try_catch_exception_ptr([&]() { f.get(); },
                    [&](std::exception_ptr const& e) {
                        log_failed_delivery(target, sequence, e);
                    });
            };

        fire_events(target, notification, batch);
        auto& deliveries = batch.results;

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
            if (first_event)
            {
                all_delivered = hpx::when_all(HPX_MOVE(deliveries))
                                    .then(hpx::launch::sync, [](auto&&) {})
                                    .share();
            }
        }
        else if (mode != delivery_mode::wait)
        {
            // Not waited for either. The failures are logged for each observer,
            // so `delivered` can't fail.
            for (hpx::future<void>& f : deliveries)
            {
                f = f.then(hpx::launch::sync, log_failure);
            }
            delivered = hpx::when_all(HPX_MOVE(deliveries))
                            .then(hpx::launch::sync, [](auto&&) {})
                            .share();
            if (first_event)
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

        // The per-target observers (above) are notified before the activity
        // observers. Only the very first event of a target triggers
        // activity_transition::first_event; later ones never repeat it (and
        // never trigger a deactivation, latched state does not disappear on
        // the publishing path). Delivered right away, unless an earlier
        // activity notification for target is still being delivered (see
        // register_observer()): it is delivered after that one then, without
        // waiting for it here. A heartbeat never waits for it.
        if (first_event)
        {
            deliver_activity_notification_in_order(
                HPX_MOVE(*first_event), HPX_MOVE(all_delivered));
        }

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        if (batch.loss_generation)
        {
            parcelset::detail::locality_lost(
                naming::get_locality_id_from_id(target), epoch,
                *batch.loss_generation);
        }
#endif

        return {.result = publish_result::applied,
            .delivered = HPX_MOVE(delivered)};
    }

    bool supervision_manager::fail_exclusive_registry_target(
        hpx::id_type const& target, std::uint64_t reservation,
        std::uint64_t epoch)
    {
        return fail_registry_target(
            target, epoch, registry_change::fence, reservation);
    }

    bool supervision_manager::fail_registry_target(hpx::id_type const& target,
        std::uint64_t epoch, registry_change change, std::uint64_t reservation)
    {
        // A lifecycle observer may be blocked in a call that locality_lost()
        // ends. Start its delivery without waiting for the observer.
        return publish_and_notify(target, event::failed, epoch,
                   delivery_mode::overtaking, change, reservation)
                   .result == publish_result::applied;
    }

    publish_result supervision_manager::publish_event_no_notify(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch,
        std::uint64_t reservation)
    {
        event_deliveries batch;
        delivery_mode mode = delivery_mode::none;
        return apply_event(target, ev, epoch, mode,
            reservation ? registry_change::mirror : registry_change::none,
            reservation, batch)
            .result;
    }

    void supervision_manager::prepare_deliveries_locked(
        hpx::id_type const& target,
        lifecycle_event_notification const& notification, delivery_mode mode,
        bool fence, event_deliveries& batch)
    {
        auto& localities = batch.localities;
        auto& result = batch.results;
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
                if (auto const pending_it = pending_initial_notifications_.find(
                        std::make_pair(target, entry.agent));
                    pending_it != pending_initial_notifications_.end() &&
                    !pending_it->second->delivered.is_ready())
                {
                    delivery.initial_pending = true;

                    // A fence waits for nothing. Neither does a terminal
                    // event published synchronously wait for a
                    // notification that waits for a background delivery:
                    // the callback running there may be the one that
                    // publishes this event. The agent drops the outdated
                    // notification later.
                    bool const overtakes = mode == delivery_mode::overtaking ||
                        (mode == delivery_mode::wait &&
                            is_terminal(notification.event) &&
                            pending_it->second->behind_background);
                    if (!overtakes)
                    {
                        o.initial = pending_it->second;
                    }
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
            if (mode == delivery_mode::heartbeat && delivery.initial_pending)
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
                if (mode != delivery_mode::overtaking)
                {
                    delivery.heartbeat = outstanding.heartbeat.delivered;
                }

                // An event published in the background waits for the one
                // published in the background before it, too: nobody
                // waits for it, so a callback may publish the next one.
                if (mode != delivery_mode::wait)
                {
                    delivery.delivered.emplace();
                    hpx::shared_future<void> done =
                        delivery.delivered->get_future().share();
                    if (mode == delivery_mode::background)
                    {
                        delivery.previous = outstanding.background;
                    }
                    else if (in_progress(outstanding.background))
                    {
                        // the next one waits for this one and for those it
                        // has overtaken
                        done = hpx::when_all(outstanding.background, done)
                                   .then(hpx::launch::sync, [](auto&&) {})
                                   .share();
                    }
                    outstanding.follows_fence = fence ||
                        (outstanding.follows_fence &&
                            in_progress(outstanding.background));
                    outstanding.background = HPX_MOVE(done);
                }
                ++outstanding.events;
            }
            ++it;
        }
    }

    void supervision_manager::fire_events(hpx::id_type const& target,
        lifecycle_event_notification const& notification,
        event_deliveries& batch)
    {
        auto& localities = batch.localities;
        auto& result = batch.results;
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
        // the last_observer_unregistered notification, if agent was the last
        // observer of target
        std::optional<activity_slot> deactivated;

        {
            using unique_lock = std::unique_lock<hpx::spinlock>;

            unique_lock l(mtx_);
            util::ignore_while_checking<unique_lock> il(&l);

            if (unregister_observer_target(target, agent))
            {
                // The epoch is read here: completing the notification below
                // lets the events waiting for it go on, which may advance the
                // epoch before the activity notification is delivered.
                deactivated = reserve_activity_notification_locked(l,
                    activity_notification{.actor = target,
                        .state = activity_state::inactive,
                        .transition =
                            activity_transition::last_observer_unregistered,
                        .event_time = std::chrono::steady_clock::now(),
                        .epoch = current_epoch_locked(target)});
            }
            remove_target_from_agents_locked(l, agent, target);
        }

        // agent is unregistered: the events waiting for the notification
        // skip it now, they need not wait for the activity notification
        if (notification)
        {
            complete_initial_notification(target, agent, notification);
        }

        // If agent was target's first observer, this may run before the
        // first_observer notification was delivered, which waits for the
        // delivery to agent of the notification of target's current state
        // (see register_observer()): this notification is then delivered
        // after it, asynchronously (see
        // reserve_activity_notification_locked()), waiting for it here would
        // never end.
        if (deactivated)
        {
            deliver_activity_notification_in_order(HPX_MOVE(*deactivated));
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

    void supervision_manager::throw_if_refusing_observers_locked(
        std::unique_lock<hpx::spinlock>& l, char const* function) const
    {
        HPX_ASSERT_OWNS_LOCK(l);

        // A locality that is leaving does not start waiting for a new
        // observer (see refuse_new_observers()).
        if (refusing_observers_.load(std::memory_order_acquire))
        {
            l.unlock();

            HPX_THROW_EXCEPTION(hpx::error::service_unavailable, function,
                "locality {} does not accept new observers anymore: it is "
                "leaving (hpx::supervision::finalize() was called)",
                agas::get_locality_id());
        }
    }

    hpx::id_type supervision_manager::register_observer(
        hpx::id_type const& target, hpx::id_type const& agent,
        std::uint64_t const epoch_filter)
    {
        std::optional<lifecycle_event_notification> initial_notification;

        // Completed once the initial notification was delivered, registered
        // in pending_initial_notifications_ under mtx_ below, so that the
        // events fire_events() delivers to agent later wait for it.
        std::shared_ptr<initial_delivery_state> initial_delivery;
        hpx::shared_future<void> initial_delivered;

        // the first_observer notification, if agent is the first observer of
        // target
        std::optional<activity_slot> first_observer;

        // The delivery of the last event of target published in the background
        // to the observers on agent's locality, if it isn't done yet: the
        // initial notification is sent after it, see below.
        hpx::shared_future<void> earlier_background;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);
            throw_if_refusing_observers_locked(
                l, "supervision_manager::register_observer");

            // insert observer into table of registered observers
            auto const [it, first] = observers_.try_emplace(target);
            if (!first &&
                std::ranges::find(it->second, agent, &observer_entry::agent) !=
                    it->second.end())
            {
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::no_success,
                    "supervision_manager::register_observer",
                    "observer already registered for target");
            }
            it->second.push_back(
                observer_entry{.agent = agent, .epoch_filter = epoch_filter});

            // insert into inverse lookup table as well (the observers_/agents_
            // invariant guarantees it isn't there yet)
            auto& targets = agents_[agent];
            HPX_ASSERT(std::ranges::find(targets, target) == targets.end());
            targets.push_back(target);

            // The first observer activates target: record the time for the
            // replay of register_activity_observer() (a target activated by
            // publish_event() keeps that earlier time), and reserve the
            // first_observer notification with the same time. It is
            // delivered asynchronously, after the initial notification (see
            // the declaration).
            if (first)
            {
                auto const activation_time = std::chrono::steady_clock::now();
                activated_at_.try_emplace(target, activation_time);

                first_observer = reserve_activity_notification_locked(l,
                    activity_notification{.actor = target,
                        .state = activity_state::active,
                        .transition = activity_transition::first_observer,
                        .event_time = activation_time,
                        .epoch = current_epoch_locked(target)},
                    true);
            }

            // An existing target gets an initial notification, a value
            // snapshot that a later publication doesn't change. An observer
            // scoped to another epoch than the current one doesn't, as in
            // fire_events().
            if (auto const sit = states_.find(target); sit != states_.end() &&
                (epoch_filter == static_cast<std::uint64_t>(-1) ||
                    epoch_filter == sit->second.epoch))
            {
                initial_notification = to_notification(sit->second);

                initial_delivery = std::make_shared<initial_delivery_state>();
                initial_delivered = initial_delivery->delivered;
                pending_initial_notifications_.insert_or_assign(
                    std::make_pair(target, agent), initial_delivery);

                // The initial notification must not overtake events of target
                // still being delivered to agent's locality in the background.
                // E.g. two registries on one locality share the state they
                // mirror for a peer: one that joins the peer while its
                // completed is still on the way to the other one would mirror
                // the new epoch first, and completed would arrive outdated.
                if (auto const outstanding_it =
                        outstanding_deliveries_.find(std::make_pair(target,
                            naming::get_locality_id_from_gid(agent.get_gid())));
                    outstanding_it != outstanding_deliveries_.end() &&
                    in_progress(outstanding_it->second.background))
                {
                    earlier_background = outstanding_it->second.background;
                    initial_delivery->behind_background = true;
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
            // for the log entry of a failed delivery
            auto const initial_sequence =
                initial_notification->event_sequence_number;

            // After the pending background deliveries, see above. If those
            // never end, neither does this one, unless agent's locality is
            // lost (see wait_for_initial_notification()).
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
            // takes mtx_ briefly, and the events that wait for this delivery
            // are sent without waiting for them. If agent's locality dies
            // before it replies, nothing may ever complete f: an event
            // published later completes the notification instead, see
            // wait_for_initial_notification().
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

        if (first_observer)
        {
            deliver_activity_notification_in_order(
                HPX_MOVE(*first_observer), HPX_MOVE(initial_delivered));
        }

        return agent;
    }

    bool supervision_manager::unregister_observer_target(
        hpx::id_type const& target, hpx::id_type const& observer_handle)
    {
        auto const it = observers_.find(target);
        if (it == observers_.end())
        {
            return false;
        }

        if (auto const oit = std::ranges::find(
                it->second, observer_handle, &observer_entry::agent);
            oit != it->second.end())
        {
            it->second.erase(oit);
        }
        if (!it->second.empty())
        {
            return false;
        }
        observers_.erase(it);

        // A target that has published an event stays tracked (see
        // register_activity_observer()) after its last observer is gone.
        if (!states_.contains(target))
        {
            activated_at_.erase(target);
        }
        return true;
    }

    std::uint64_t supervision_manager::current_epoch_locked(
        hpx::id_type const& target) const
    {
        auto const it = states_.find(target);
        return it != states_.end() ? it->second.epoch : 0;
    }

    void supervision_manager::unregister_observer(
        hpx::id_type const& observer_handle)
    {
        // the last_observer_unregistered notifications of the targets whose
        // last observer this removes
        std::vector<activity_slot> deactivated;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            auto const it = agents_.find(observer_handle);
            if (it == agents_.end())
            {
                // The handle was returned by register_activity_observer(), or
                // by neither registration API. Rejected before touching any
                // state or dispatching deactivate_and_wait below.
                bool const is_activity_observer =
                    std::ranges::find(activity_observers_, observer_handle,
                        &observer_entry::agent) != activity_observers_.end();
                l.unlock();

                if (is_activity_observer)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "supervision_manager::unregister_observer",
                        "observer_handle was not returned by "
                        "register_observer()");
                }
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "supervision_manager::unregister_observer",
                    "observer_handle does not represent a handle previously "
                    "returned by register_observer()");
            }

            // remove observer from all targets
            for (hpx::id_type const& target : it->second)
            {
                if (unregister_observer_target(target, observer_handle))
                {
                    deactivated.push_back(reserve_activity_notification_locked(
                        l,
                        activity_notification{.actor = target,
                            .state = activity_state::inactive,
                            .transition =
                                activity_transition::last_observer_unregistered,
                            .event_time = std::chrono::steady_clock::now(),
                            .epoch = current_epoch_locked(target)}));
                }
            }
            agents_.erase(it);
        }

        // Delivered right away, unless an earlier activity notification for
        // the same target is still being delivered (see register_observer()):
        // it is delivered after that one then, without waiting for it here
        // (see reserve_activity_notification_locked()).
        for (activity_slot& slot : deactivated)
        {
            deliver_activity_notification_in_order(HPX_MOVE(slot));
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
    // inverse lookup), its activated_at_ entry, and its await_terminal()
    // waiters of all epochs, which are completed with stale_state right away
    // instead of when their deadline expires.
    void supervision_manager::remove_target(hpx::id_type const& target)
    {
        // Explicit removal clears the shadow, even when registries still
        // hold it. Their entries keep their references until they leave.
        remove_target_impl(target, target_cleanup::unconditional);
    }

    std::optional<lifecycle_state> supervision_manager::acquire_registry_target(
        hpx::id_type const& target, std::uint64_t& reservation)
    {
        std::lock_guard l(mtx_);
        std::optional<lifecycle_state> snapshot;
        if (auto const it = states_.find(target); it != states_.end())
            snapshot = it->second;

        auto& owner = registry_owners_[target];
        if (owner.count == 0)
            owner.generation = ++next_registry_generation_;
        reservation = owner.generation;
        if (owner.count++ == 0 && snapshot &&
            snapshot->last_event == event::unknown)
        {
            owner.rollback_cleanup_epoch = snapshot->epoch;
        }
        return snapshot;
    }

    bool supervision_manager::commit_registry_target(hpx::id_type const& target,
        std::uint64_t reservation, std::uint64_t epoch)
    {
        std::lock_guard l(mtx_);
        auto const it = registry_owners_.find(target);
        if (it == registry_owners_.end() ||
            it->second.generation != reservation)
            return false;
        auto& owner = it->second;
        if (owner.committed_epoch < epoch)
            owner.committed_epoch = epoch;
        if (owner.pending_fence <= epoch)
            owner.pending_fence.reset();
        return true;
    }

    void supervision_manager::release_registry_target(
        hpx::id_type const& target, std::uint64_t reservation,
        bool preserve_record)
    {
        remove_target_impl(target,
            preserve_record ? target_cleanup::preserve_record_on_release :
                              target_cleanup::release,
            reservation);
    }

    void supervision_manager::remove_target_impl(hpx::id_type const& target,
        target_cleanup mode, std::uint64_t reservation)
    {
        // the epoch target was in before its state was removed
        std::uint64_t epoch_at_removal = 0;
        waiters_t waiters;

        // the last_observer_unregistered notification, if target was tracked
        // (see register_activity_observer())
        std::optional<activity_slot> deactivated;

        {
            using unique_lock = std::unique_lock<hpx::spinlock>;

            unique_lock l(mtx_);
            util::ignore_while_checking<unique_lock> il(&l);

            // Releasing the last owner and detaching the target state must
            // be atomic with acquisition by another registry.
            auto owner = registry_owners_.find(target);
            if (mode == target_cleanup::unconditional)
            {
                // Forget the lifecycle, but an active registry still has its
                // remote subscription. Its next event can seed a new shadow.
                if (owner != registry_owners_.end())
                {
                    if (!owner->second.committed_epoch)
                        registry_owners_.erase(
                            owner);    // only tentative joins
                    else
                    {
                        owner->second.rollback_cleanup_epoch.reset();
                        owner->second.pending_fence.reset();
                        owner->second.committed_epoch = 0;
                    }
                }
            }
            else
            {
                while (true)
                {
                    owner = registry_owners_.find(target);
                    if (owner == registry_owners_.end() ||
                        owner->second.generation != reservation)
                        return;
                    if (owner->second.count != 1 ||
                        !owner->second.pending_fence)
                        break;
                    auto const pending = *owner->second.pending_fence;
                    l.unlock();
                    std::exception_ptr failure;
                    try
                    {
                        fail_registry_target(target, pending,
                            registry_change::deferred_fence, reservation);
                    }
                    catch (...)
                    {
                        failure = std::current_exception();
                    }
                    if (failure)
                    {
                        l.lock();
                        owner = registry_owners_.find(target);
                        if (owner != registry_owners_.end() &&
                            owner->second.generation == reservation &&
                            owner->second.pending_fence == pending)
                            owner->second.pending_fence.reset();
                        l.unlock();
                        remove_target_impl(target, mode, reservation);
                        std::rethrow_exception(failure);
                    }
                    l.lock();
                }
                auto const state = states_.find(target);
                auto const epoch =
                    state == states_.end() ? 0 : state->second.epoch;

                // A graceful leave may defer cleanup to a pending join. Its
                // rollback may retire only the lifecycle the leave observed.
                if (mode == target_cleanup::release)
                {
                    if (state == states_.end())
                        owner->second.rollback_cleanup_epoch.reset();
                    else
                        owner->second.rollback_cleanup_epoch =
                            state->second.epoch;
                }
                if (--owner->second.count != 0)
                    return;

                bool const retire =
                    owner->second.rollback_cleanup_epoch == epoch ||
                    mode == target_cleanup::release;
                registry_owners_.erase(owner);
                if (!retire ||
                    (state != states_.end() &&
                        is_terminal(state->second.last_event)))
                    return;
            }

            bool was_tracked = false;
            if (auto const it = states_.find(target); it != states_.end())
            {
                was_tracked = true;
                epoch_at_removal = it->second.epoch;
                states_.erase(it);
            }

            if (auto const it = observers_.find(target); it != observers_.end())
            {
                was_tracked = true;
                for (auto const& [agent, _] : it->second)
                {
                    remove_target_from_agents_locked(l, agent, target);
                }
                observers_.erase(it);
            }

            activated_at_.erase(target);
            waiters = drain_waiters_locked(
                l, target, 0, (std::numeric_limits<std::uint64_t>::max)());

            if (was_tracked)
            {
                deactivated = reserve_activity_notification_locked(l,
                    activity_notification{.actor = target,
                        .state = activity_state::inactive,
                        .transition =
                            activity_transition::last_observer_unregistered,
                        .event_time = std::chrono::steady_clock::now(),
                        .epoch = epoch_at_removal});
            }
        }

        complete_waiters(
            HPX_MOVE(waiters), [epoch_at_removal](waiter_key const& w) {
                return waiter_error(hpx::error::stale_state,
                    "supervision_manager::remove_target",
                    "await_terminal() waiter for target {} was invalidated: "
                    "epoch advanced to {} before the awaited epoch {} reached "
                    "a terminal event",
                    w.target, epoch_at_removal, w.epoch);
            });

        // Delivered right away, unless an earlier activity notification for
        // target is still being delivered (see register_observer()): it is
        // delivered after that one then, without waiting for it here (see
        // reserve_activity_notification_locked()).
        if (deactivated)
        {
            deliver_activity_notification_in_order(HPX_MOVE(*deactivated));
        }
    }

    void supervision_manager::deliver_activity_notification(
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
                [&]() { fire_activity_event(observer, notification); },
                [&](std::exception_ptr const&) {
                    // Best effort: one activity observer's failure must not
                    // prevent delivery to the remaining activity observers,
                    // and it doesn't change the state of the target, as for
                    // the per-target observers (see log_failed_delivery()).
                });
        }
    }

    supervision_manager::activity_slot
    supervision_manager::reserve_activity_notification_locked(
        [[maybe_unused]] std::unique_lock<hpx::spinlock>& l,
        activity_notification const& notification, bool const asynchronous)
    {
        HPX_ASSERT_OWNS_LOCK(l);

        activity_slot slot{.notification = notification,
            .observers = activity_observers_,
            .id = ++next_delivery_id_,
            .delivered = {},
            .delivered_future = {},
            .predecessor = {},
            .asynchronous = false};
        slot.delivered_future = slot.delivered.get_future().share();

        // Wait for the last asynchronous notification for target, if it was
        // not delivered yet.
        auto const it =
            pending_activity_notifications_.find(notification.actor);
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
            pending_activity_notifications_.insert_or_assign(notification.actor,
                pending_delivery{
                    .id = slot.id, .delivered = slot.delivered_future});
        }
        return slot;
    }

    void supervision_manager::deliver_activity_notification_in_order(
        activity_slot slot, hpx::shared_future<void> after)
    {
        auto deliver = [this, id = slot.id,
                           delivered = HPX_MOVE(slot.delivered),
                           notification = HPX_MOVE(slot.notification),
                           observers = HPX_MOVE(slot.observers)]() mutable {
            // best effort, see deliver_activity_notification()
            hpx::detail::try_catch_exception_ptr(
                [&]() {
                    deliver_activity_notification(notification, observers);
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
            run_on_new_thread(HPX_MOVE(deliver));
        }
        else
        {
            hpx::when_all(HPX_MOVE(predecessors))
                .then(hpx::launch::sync,
                    [deliver = HPX_MOVE(deliver)](auto&&) mutable {
                        run_on_new_thread(HPX_MOVE(deliver));
                    });
        }
    }

    void supervision_manager::fire_activity_event(
        hpx::id_type const& agent, activity_notification notification)
    {
        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            // check again if the agent is still registered as an activity
            // observer
            if (std::ranges::find(activity_observers_, agent,
                    &observer_entry::agent) == activity_observers_.end())
            {
                return;
            }
        }

        // Once tidy() has started (and while the runtime is shutting down), a
        // remote agent's locality may be gone already and its reply may never
        // arrive. Drop a remote agent instead of blocking shutdown on it. A
        // remote agent on a locality that is still alive also stops receiving
        // notifications, including the last_observer_unregistered ones for
        // the targets tidy() removes: they are dropped once teardown has
        // started, so nothing should rely on them at shutdown. A local agent
        // is always waited for: it cannot become unreachable, and its
        // callback has to complete before deliver_activity_notification()
        // returns.
        std::uint32_t const agent_locality =
            naming::get_locality_id_from_gid(agent.get_gid());
        bool const remote = agent_locality != agas::get_locality_id();
        auto const unreachable = [&]() {
            return parcelset::locality_was_disconnected(agent_locality) ||
                (remote &&
                    (tearing_down_.load(std::memory_order_acquire) ||
                        hpx::is_stopped_or_shutting_down()));
        };

        bool erase_agent = true;
        if (!unreachable())
        {
            using action_type =
                activity_agent_component::invoke_if_active_action;
            hpx::future<bool> keep_registered = hpx::async(hpx::launch::task,
                action_type(), agent, HPX_MOVE(notification));

            // wait in slices, so that a reply that never comes (the agent's
            // locality left) doesn't block teardown
            while (keep_registered.wait_for(std::chrono::milliseconds(100)) !=
                    hpx::future_status::ready &&
                !unreachable())
            {
            }
            erase_agent = !keep_registered.is_ready() || !keep_registered.get();
        }

        if (erase_agent)
        {
            std::unique_lock<hpx::spinlock> l(mtx_);
            std::erase_if(
                activity_observers_, [&agent](observer_entry const& entry) {
                    return entry.agent == agent;
                });
        }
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
            throw_if_refusing_observers_locked(
                l, "supervision_manager::register_activity_observer");

            // Union of states_ and observers_ keys: a target counts as tracked
            // if it has ever published an event (states_ entry exists) or
            // currently has at least one per-target observer (observers_ entry
            // exists; unregister_observer_target() never leaves an empty entry
            // behind, see there). Deliberately not a merged reference count:
            // either signal on its own is sufficient. A target with observers
            // only is in epoch 0.
            std::map<hpx::id_type, std::uint64_t> tracked;
            for (auto const& [target, state] : states_)
            {
                tracked.emplace(target, state.epoch);
            }
            for (auto const& target : observers_ | std::views::keys)
            {
                tracked.try_emplace(target, 0);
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
                [&]() { fire_activity_event(agent, notification); },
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
        waiters_t waiters;

        {
            std::unique_lock<hpx::spinlock> l(mtx_);

            waiters_closed_ = true;
            waiters = HPX_MOVE(waiters_);
            waiters_.clear();
            earliest_deadline_ =
                (std::chrono::steady_clock::time_point::max) ();

            // A sweep_timer_callback() invocation already in flight may have
            // drained expired waiters before they could be drained above,
            // and completes them only after releasing mtx_. Wait for it, so
            // that no waiter is still pending once this function returns.
            while (callbacks_in_flight_ > 0)
            {
                shutdown_cv_.wait(l);
            }
        }

        // on this thread: this function promises that they are completed once
        // it returns
        for (auto& [key, entries] : waiters)
        {
            std::exception_ptr const e =
                waiter_error(hpx::error::invalid_status,
                    "supervision_manager::cancel_all_waiters",
                    "await_terminal() waiter for target {} at epoch {} was "
                    "invalidated: the runtime is shutting down",
                    key.target, key.epoch);
            for (waiter_entry& entry : entries)
            {
                // one failure doesn't leave the other waiters behind
                try
                {
                    entry.promise.set_exception(e);
                }
                catch (...)
                {
                    log_waiter_failure("cancelling an await_terminal() waiter",
                        std::current_exception());
                }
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
