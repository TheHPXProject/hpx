//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/supervision_dispatch/discovery.hpp>
#include <hpx/supervision_dispatch/dispatch_api.hpp>
#include <hpx/supervision_dispatch/registry.hpp>
#include <hpx/supervision_dispatch/root_locality.hpp>
#include <hpx/supervision_dispatch/testing.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

    // This locality's failure-detection timeout: set by the configuration
    // (hpx.supervision.failure_detection_timeout) or by
    // hpx::supervision::set_failure_detection_timeout, see
    // hpx::supervision::get_failure_detection_timeout. Read anew by each
    // sweep and heartbeat, so a changed timeout applies from the next one.
    std::chrono::milliseconds current_failure_detection_poll_timeout()
    {
        return hpx::supervision::get_failure_detection_timeout();
    }

    // Interval must stay comfortably below the detector's poll_timeout so a
    // stale-sweep counter (once added) reliably observes progress before
    // fencing. A fourth of the poll_timeout gives at least one heartbeat per
    // sweep even under scheduling jitter.
    //
    // At least a millisecond: a timeout of less than four would give none,
    // and the heartbeats would be sent without pause.
    std::chrono::milliseconds current_heartbeat_interval()
    {
        return (std::max) (current_failure_detection_poll_timeout() / 4,
            std::chrono::milliseconds(1));
    }

    // The four states of the supervision-dispatch lifecycle. Transitions are
    // always driven by a successful compare_exchange on dispatch_state::state,
    // so exactly one caller ever "wins" each transition and is responsible for
    // the side effects that go with it.
    enum class dispatcher_lifecycle_state : std::uint8_t
    {
        uninitialized = 0,
        initializing = 1,
        active = 2,
        finalizing = 3
    };

    // File-local singleton holding all mutable state for init()/finalize()/
    // is_initialized(). A single instance is shared by every caller on this
    // locality via get_dispatch_state() below.
    struct dispatch_state
    {
        // Monotonically increasing epoch, incremented once per successful
        // init() call, and used as the epoch argument to the completed-event
        // publish_event() call.
        std::atomic<std::uint64_t> epoch_{0};

        // The locally owned registry component. Only non-null while state is
        // initializing/active; reset to nullptr (destroying the underlying
        // components via client_'s default manage_lifetime=true) once
        // finalize() unregisters their names.
        hpx::supervision::registry registry_;

        // Shared handle to the in-flight init() call's outcome, published by
        // the transition winner immediately after it wins the uninitialized ->
        // initializing compare_exchange, and cleared (reset) once that call
        // settles (whether it succeeds, throws, or rolls back). Concurrent
        // callers observing state == initializing attach to this shared_future
        // instead of starting a second, redundant init sequence.
        hpx::shared_future<hpx::supervision::registry> in_flight_init_;

        // Owned/guarded the same way registry_ already are.
        // failure_detection_task_ holds the running poll loop so finalize() can
        // join it before tearing down registry_.
        hpx::future<void> failure_detection_task_;

        // Owned/guarded the same way failure_detection_task_ is. Keeps the
        // local locality's last_event/timestamp/sequence-number moving while
        // active, so failure_detection_loop() on peer localities can
        // distinguish idle-but-alive from actually dead.
        hpx::future<void> heartbeat_task_;

        // Cooperative stop flag. Checked at loop-top and per-peer so a call to
        // finalize() can interrupt an in-flight poll cycle promptly instead of
        // waiting out the full await_terminal timeout.
        std::atomic<bool> stop_failure_detection_{false};

        // Cooperative stop flag for heartbeat_loop(), mirroring
        // stop_failure_detection_.
        std::atomic<bool> stop_heartbeat_{false};

        // Current lifecycle state. Read (via is_initialized()) without locking
        // mtx_; all writes happen only while transitioning under a winning
        // compare_exchange, matched by the corresponding side effects being
        // fully applied (init) or fully undone (finalize/rollback) before the
        // state becomes externally visible as active/uninitialized again.
        std::atomic<dispatcher_lifecycle_state> state_{
            dispatcher_lifecycle_state::uninitialized};

        // Guards registry_ and in_flight_init_ together, since both
        // are read-modify-write as a unit whenever a lifecycle transition is in
        // progress (a losing caller reading in_flight_init_ must never observe
        // a partially-constructed registry_, and vice versa).
        hpx::spinlock mtx_;

        // Testing infrastructure: track ongoing await_terminal calls.
        std::atomic<bool> sweep_in_flight_{false};

        // The suspicions failure detection published on this locality (see
        // suspect_silent_peers()), counted per peer locality id. A suspicion
        // advances the sequence number of the state mirrored for the peer just
        // like a sign of life of the peer does, so the probes subtract these
        // from the advance to tell whether the peer itself made progress (see
        // probe_peer_silence()). Only ever incremented: the probes use
        // differences, which stay valid when a peer leaves and joins again.
        //
        // suspicions_mtx_ guards the map. It is held while a suspicion is
        // published and counted, and while a probe reads the mirrored state
        // and the count (see observe_peer()), so that a probe never sees a
        // suspicion in the one without the other. An hpx::mutex: publishing
        // may suspend the calling thread.
        hpx::mutex suspicions_mtx_;
        std::unordered_map<std::uint32_t, std::uint64_t> suspicions_;

        // Whether this locality joins the peers announcing themselves (see
        // init_params::auto_join and announce_to_peers()). Set by an init()
        // asked to when it starts, cleared if that init() fails, and by
        // finalize() and release_at_runtime_shutdown() before they tear down
        // registry_. Guarded by mtx_.
        bool auto_join_ = false;

        // Counts the init() calls that started a cycle, i.e. that won the
        // uninitialized -> initializing transition. An automatic join is
        // bound to the cycle it was accepted in (see auto_join()): a join
        // still in flight when that cycle ends, and a new one starts, must
        // neither be recorded in the new cycle's auto_joins_ nor go through
        // the new cycle's registry. Guarded by mtx_.
        std::uint64_t cycle_ = 0;

        // The peers that announced themselves while this locality was still
        // initializing, i.e. before registry_ was installed, each with the
        // registry of this locality it announced itself to; they are joined
        // once init() succeeded, if that is the registry of this cycle (see
        // auto_join()). Guarded by mtx_.
        std::vector<std::pair<hpx::id_type, hpx::naming::gid_type>>
            announced_while_initializing_;

        // The joins started for announcing peers that may still be in
        // flight, with the locality each of them joins, so that finalize()
        // can retract the ones that complete only after it started. Pruned
        // of the completed ones whenever a join is added. Guarded by mtx_.
        std::vector<
            std::pair<hpx::id_type, hpx::future<hpx::supervision::joined_peer>>>
            auto_joins_;

        // The joins of this cycle that completed: those of its discovery
        // pass, and the automatic joins moved here from auto_joins_ once they
        // completed. finalize() leaves each of them, so that the cycle takes
        // back what it joined, and only that: a join of the same peer by
        // someone else (e.g. the application, through the registry init()
        // returned) holds a reference of its own, which stays (see
        // registry::leave()). Guarded by mtx_.
        std::vector<hpx::supervision::joined_peer> joins_;

        // The runtime release_at_runtime_shutdown() has been registered with
        // as a shutdown function, if any. This state outlives the runtime (it
        // is process-static), so the function is registered once per
        // runtime: by the first init() of a runtime, and again by the first
        // init() of the next runtime in this process. The function clears
        // this when it runs; comparing with the current runtime covers a
        // runtime that ended without running its shutdown functions (e.g.
        // after hpx::stop()). Only ever accessed with relaxed ordering: it
        // publishes no other data, and only the single winner of the
        // uninitialized -> initializing transition (see init()) registers.
        std::atomic<hpx::runtime const*> shutdown_function_runtime_{nullptr};

        // Set once finalize() starts, cleared by the next init(): the
        // registries of this locality join no peers in between, see
        // detail::refuses_joins(). Unlike state_, it stays set once finalize()
        // has returned, as a registry handle may be kept beyond it. Relaxed:
        // it publishes no other data, a join that raced with finalize() is
        // refused by the supervision manager (refuse_new_observers()).
        std::atomic<bool> refusing_joins_{false};

        // A parcelport's hint that it has lost a peer (see
        // on_locality_suspected), per locality id. The probe of such a peer
        // doesn't wait for a terminal event first: it suspects the peer at
        // once and looks whether it is silent (see failure_detection_loop).
        // Each probe waits for the hint with a promise of its own, which it
        // takes back when it ends without the hint (see wait_for_hint and
        // stop_waiting_for_hint), so that the probes of a peer that is never
        // hinted leave nothing behind. A hint that comes while no probe
        // waits is kept for the next one. Guarded by hints_mtx_, a
        // spinlock: it is never held across a suspension (unlike
        // suspicions_mtx_), and no promise is set or destroyed under it, as
        // that runs what waits for it.
        struct hint
        {
            // the probes that wait, by the number of their wait
            std::vector<std::pair<std::uint64_t, hpx::promise<void>>> waiting;

            // a hint came while no probe waited
            bool pending = false;
        };
        hpx::spinlock hints_mtx_;
        std::unordered_map<std::uint32_t, hint> hints_;
        std::uint64_t last_hint_wait_ = 0;    // guarded by hints_mtx_
    };

    // Singleton constructed on first use and shared by every
    // init()/finalize()/is_initialized() call on this locality.
    //
    // It is deliberately never destroyed. A process that exits without
    // calling finalize() (e.g. through exit() from an HPX thread) would
    // otherwise destroy registry_ while its name is still registered, and
    // registry_'s destructor would unregister that name. As the name is kept
    // on locality 0 (see registry_name()), that is a remote AGAS call, made
    // from a static destructor long after the runtime has stopped. On
    // Windows, static destructors run on the exiting thread after all other
    // threads, including the parcelport's, were killed, so the reply never
    // arrives and the process never finishes exiting. finalize() already
    // releases everything that has to be released while the runtime is up,
    // so nothing is lost by leaking the (small) object itself.
    dispatch_state& get_dispatch_state() noexcept
    {
        // The allocation happens only once, on the first use of supervision
        // dispatch on this locality. If even that small allocation fails,
        // nothing could work anyway, so terminating (as noexcept implies) is
        // the right response.
        // NOLINTNEXTLINE(bugprone-unhandled-exception-at-new)
        static dispatch_state& state = *new dispatch_state();
        return state;
    }

    // Publishes event::started for this locality again and again, at the
    // epoch of the cycle being initialized, until stop is set. Runs while
    // run_init_sequence() holds for its discovery pass, which may take up to
    // half of init_params::discovery_timeout if a candidate never registers
    // its name (see discover_and_join()). The registry name of this locality
    // is registered before that pass, so peers may join it and watch it with
    // their failure detection meanwhile. heartbeat_loop() starts only after
    // the pass, and without this a pass longer than about two detection
    // windows (poll_timeout doesn't follow discovery_timeout) would look
    // like silence: the peers would fence this live locality.
    //
    // It republishes event::started rather than event::running, the
    // locality isn't running yet, and started -> started is a valid
    // transition. Every publication advances the event sequence number,
    // which is what failure detection on the peers checks (see
    // probe_peer_silence()). Paced like heartbeat_loop().
    void pulse_while_initializing(std::atomic<bool> const& stop,
        hpx::id_type const& here, std::uint64_t const epoch)
    {
        constexpr std::chrono::milliseconds stop_check_slice{20};

        // Relaxed: the flag only tells this loop to end, it publishes
        // nothing. run_init_sequence() waits for this function to return
        // before it goes on.
        while (!stop.load(std::memory_order_relaxed))
        {
            // Sleep for one heartbeat interval, in slices, so that setting
            // stop ends the wait soon. pace_consecutive_sweeps() can't be
            // used, it ends right away while the dispatcher isn't active yet.
            auto remaining = current_heartbeat_interval();
            while (
                !stop.load(std::memory_order_relaxed) && remaining.count() > 0)
            {
                auto const slice = (std::min) (remaining, stop_check_slice);
                hpx::this_thread::sleep_for(slice);
                remaining -= slice;
            }

            if (stop.load(std::memory_order_relaxed))
            {
                break;
            }

            // Published like the heartbeat: an observer that doesn't respond
            // delays neither the pulses for the others nor the end of this
            // loop. Best-effort: a failed publication only misses one pulse.
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::supervision::get_supervision_manager().publish_heartbeat(
                here, hpx::supervision::event::started, epoch, ec);
        }
    }

    // Builds a ready shared_future carrying a copy of the currently-active
    // registry_, taken under mtx_ so the read never observes a partially-
    // constructed registry racing a concurrent init()/finalize() transition.
    // Used by every "already active" return path in init().
    hpx::shared_future<hpx::supervision::registry> make_active_handle(
        dispatch_state& ds)
    {
        std::scoped_lock<hpx::spinlock> l(ds.mtx_);
        return hpx::make_ready_future(ds.registry_);
    }

    // Called by run_init_sequence() when this locality's registry name (see
    // hpx::supervision::registry_name()) is bound already, so that the
    // registry just created couldn't be registered under it. Only the
    // dispatcher of this locality binds that name, and while it initializes
    // it has no other registry, so the binding is stale: it is left over
    // from an earlier cycle whose finalize() could not unregister the name,
    // e.g. because locality 0, which keeps all registry names, couldn't be
    // reached then. Ignoring it would make this cycle active with a
    // registry the published name doesn't identify, and no later init()
    // call would publish it while this cycle is active. So the stale
    // binding is replaced. Unregistering it also hands back the reference
    // the binding held, which releases the old registry.
    void replace_stale_name(hpx::supervision::registry const& local_registry)
    {
        std::string const name =
            hpx::supervision::registry_name(hpx::get_locality_id());

        // The name may have been unregistered meanwhile, by a locality that
        // took this one for lost (see server::registry::cleanup_failed_peer()),
        // which is fine: it is registered again below.
        hpx::error_code ec(hpx::throwmode::lightweight);
        [[maybe_unused]] hpx::id_type const stale =
            hpx::agas::unregister_name(hpx::launch::sync, name, ec);

        if (!hpx::agas::register_name(
                hpx::launch::sync, name, local_registry.get_id()))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "hpx::supervision::init",
                "the registry name of this locality is bound to another "
                "registry, and couldn't be replaced");
        }
    }

    // Signals both background loops to stop and waits for them to end. Used
    // by every path that stops the loops: finalize(), the release of the
    // dispatcher state at runtime shutdown, and the testing helper
    // stop_background_loops(). The futures are taken out under the lock, the
    // waiting happens without it.
    void join_background_loops(dispatch_state& ds)
    {
        // Release, so a loop that observes a flag with an acquire load (see
        // needs_stopping()) also observes everything done before the stop
        // was requested; the loops' relaxed checks only need to see the flag
        // eventually.
        ds.stop_failure_detection_.store(true, std::memory_order_release);
        ds.stop_heartbeat_.store(true, std::memory_order_release);

        hpx::future<void> local_heartbeat_task;
        hpx::future<void> local_failure_detection_task;
        {
            std::scoped_lock<hpx::spinlock> l(ds.mtx_);
            local_heartbeat_task = HPX_MOVE(ds.heartbeat_task_);
            local_failure_detection_task = HPX_MOVE(ds.failure_detection_task_);
        }
        if (local_heartbeat_task.valid())
        {
            local_heartbeat_task.wait();
        }
        if (local_failure_detection_task.valid())
        {
            local_failure_detection_task.wait();
        }
    }

    // Registered as a shutdown function of the runtime by the first init() of
    // a runtime (see run_init_sequence()). The dispatcher state is
    // process-static, but the registry it holds and the background loops it
    // tracks belong to one runtime. An application doesn't have to call
    // finalize() for the runtime to shut down (the loops end on their own,
    // see runtime_is_shutting_down()), so without this the state would stay
    // active past the runtime's end: a later runtime in the same process
    // would get the registry of the old one back from init(), and no
    // background loops would run for it.
    //
    // This only resets this locality's dispatcher state and removes its
    // registry. Unlike finalize() it doesn't publish event::completed: a
    // locality that leaves without finalizing supervision is not a graceful
    // departure as far as supervision is concerned (a worker simulating a
    // crash relies on that, see testing::stop_background_loops()). It does
    // unregister the registry name, as finalize() does: the registry ends
    // with this runtime, and a name left behind would point a locality
    // discovering its peers later to a registry that is gone (it would wait
    // for it until its discovery timeout). Peers don't take the name going
    // away as a graceful departure, they go by the published events. It runs as
    // a shutdown function, after all pre-shutdown functions, so that a
    // finalize() called from a pre-shutdown function still does its full
    // work; this function finds the dispatcher uninitialized then.
    void release_at_runtime_shutdown()
    {
        dispatch_state& ds = get_dispatch_state();

        // The function lists of this runtime are gone after it shut down, the
        // first init() of the next runtime registers this function again.
        ds.shutdown_function_runtime_.store(nullptr, std::memory_order_relaxed);

        // An init() still in flight would make the dispatcher active after
        // this function returned. Usually none can be: termination detection
        // waits for all HPX threads, init() included. A locality that
        // disconnects while another of its threads initializes is the
        // exception, so wait for that init() to settle. Acquire pairs with the
        // state transitions of init(), so the in-flight future (or the
        // registry) is visible once the state says so.
        while (ds.state_.load(std::memory_order_acquire) ==
            dispatcher_lifecycle_state::initializing)
        {
            hpx::shared_future<hpx::supervision::registry> in_flight;
            {
                std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                in_flight = ds.in_flight_init_;
            }
            if (in_flight.valid())
            {
                // Becomes ready only after the state left 'initializing'.
                in_flight.wait();
                break;
            }

            // The winner of the transition hasn't published its future yet,
            // see the same window in init().
            hpx::this_thread::yield();
        }

        // Only an active dispatcher has anything to release. If finalize()
        // runs concurrently, it wins the transition and releases everything
        // itself. Acquire-release on success: the registry and the tasks
        // installed by init() have to be visible here, and the transition has
        // to be visible to everyone checking is_initialized().
        if (auto expected = dispatcher_lifecycle_state::active;
            !ds.state_.compare_exchange_strong(expected,
                dispatcher_lifecycle_state::finalizing,
                std::memory_order_acq_rel, std::memory_order_acquire))
        {
            return;
        }

        // The loops have ended already (or end now) because the runtime is
        // shutting down, see needs_stopping().
        join_background_loops(ds);

        // Release this locality's reference to the registry while the runtime
        // still exists, a reference held past the runtime's end would be
        // released only during static destruction.
        //
        // Drop the joins of this cycle as well: they belong to this runtime,
        // and neither the automatic joins still in flight nor the completed
        // ones may show up in the next runtime's cycle. Unlike finalize(),
        // this doesn't leave the peers joined: what a leave cleans up on this
        // locality ends with the runtime. They are moved out under the lock,
        // but released without holding it.
        hpx::supervision::registry local_registry;
        std::vector<
            std::pair<hpx::id_type, hpx::future<hpx::supervision::joined_peer>>>
            auto_joins;
        std::vector<hpx::supervision::joined_peer> joins;
        {
            std::scoped_lock<hpx::spinlock> l(ds.mtx_);
            local_registry = HPX_MOVE(ds.registry_);
            ds.in_flight_init_ =
                hpx::shared_future<hpx::supervision::registry>();

            // No more automatic joins, see auto_join().
            ds.auto_join_ = false;
            ds.announced_while_initializing_.clear();
            auto_joins.swap(ds.auto_joins_);
            joins.swap(ds.joins_);
        }

        // Unregister the name explicitly (best-effort, as finalize() does).
        // Dropping the last copy of the registry would unregister it as well
        // (it was registered with client_base's default
        // manage_lifetime=true), but the application may still hold a copy
        // returned by init(), which would keep the name registered until
        // that copy goes away, possibly after the runtime has ended.
        //
        // A locality that another one removed (hpx::force_disconnect()) can't
        // reach locality 0 anymore, which keeps all registry names (see
        // hpx::supervision::registry_name()): unregistering the name would
        // wait for an answer that never comes, and this locality would never
        // stop. Leave the name registered then, and stop the registry from
        // unregistering it once its last copy goes away, for the same reason.
        // The name is left to the peers: a locality that fences this one
        // removes it (see server::registry::unregister_lost_peer_name()).
        if (hpx::supervision::get_supervision_manager().was_removed())
        {
            [[maybe_unused]] std::string const name =
                local_registry.release_registered_name();
        }
        else
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            local_registry.unregister_name(hpx::launch::sync, ec);
        }

        local_registry = hpx::supervision::registry();

        // Re-arm for the next runtime. Release pairs with the acquire loads
        // in init() and is_initialized().
        ds.state_.store(dispatcher_lifecycle_state::uninitialized,
            std::memory_order_release);
    }

    // Makes sure release_at_runtime_shutdown() runs when the current runtime
    // shuts down, registering it once per runtime. The runtime runs its
    // shutdown functions however it ends: hpx::finalize(), hpx::disconnect(),
    // or another locality removing this one with hpx::force_disconnect()
    // (see runtime_support::shutdown()).
    void register_release_at_runtime_shutdown(dispatch_state& ds)
    {
        // Relaxed is enough, see shutdown_function_runtime_.
        hpx::runtime const* rt = hpx::get_runtime_ptr();
        if (ds.shutdown_function_runtime_.exchange(
                rt, std::memory_order_relaxed) == rt)
        {
            return;    // already registered with this runtime
        }

        hpx::detail::try_catch_exception_ptr(
            [&]() {
                hpx::register_shutdown_function(&release_at_runtime_shutdown);
            },
            [&](std::exception_ptr const& e) {
                // Not registered (the runtime is too far into shutting down
                // already), let the next init() try again.
                ds.shutdown_function_runtime_.store(
                    nullptr, std::memory_order_relaxed);
                std::rethrow_exception(e);
            });
    }

    // See hpx::supervision::testing::set_init_hook_for_testing().
    hpx::spinlock init_hook_mtx;
    hpx::function<void()> init_hook;

    void run_init_hook()
    {
        hpx::function<void()> hook;
        {
            std::scoped_lock<hpx::spinlock> l(init_hook_mtx);
            hook = init_hook;
        }
        if (hook)
        {
            hook();
        }
    }

    // Runs the actual initialization sequence. Only ever invoked by the caller
    // that won the uninitialized -> initializing transition. Returns the peers
    // the discovery pass joined.
    std::vector<hpx::supervision::discovered_peer> run_init_sequence(
        hpx::supervision::init_params const& params)
    {
        dispatch_state& ds = get_dispatch_state();

        // Before anything else, as the dispatcher state outlives the runtime:
        // make sure it is reset when the runtime shuts down, even if the
        // application never calls finalize().
        register_release_at_runtime_shutdown(ds);

        // Steps 1-2: create the local registry and publish event::started
        // before it is registered, so no peer can ever discover and join a
        // not-yet-started locality.
        hpx::id_type const& here = hpx::find_here();

        // Create the registry before accepting observers and joins again
        // below: its construction may throw, before the rollback below is in
        // place, and would leave them accepted then. Nobody can join it before
        // its name is registered anyway.
        auto local_registry = hpx::supervision::registry(here);

        // A finalize() before refused new observers and joins, accept them
        // again. Before the discovery below, which joins the peers found.
        // Remember whether they were refused: if this initialization fails,
        // the rollback below closes them again, as nothing that serves
        // observers and joins (heartbeat, failure detection) runs then.
        bool const was_refusing =
            ds.refusing_joins_.exchange(false, std::memory_order_relaxed);
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::supervision::get_supervision_manager().refuse_new_observers(
                false, ec);
        }

        std::vector<hpx::supervision::discovered_peer> joined;

        // The epoch of this cycle, set once event::started was published
        // under it (0 before): a rollback ends that epoch with a terminal
        // event, see below.
        std::uint64_t started_epoch = 0;
        hpx::detail::try_catch_exception_ptr(
            [&]() {
                // New, strictly increasing epoch for this cycle's event::start
                // publication.
                std::uint64_t const new_epoch = ++ds.epoch_;
                hpx::supervision::publish_event(
                    here, hpx::supervision::event::started, new_epoch);
                started_epoch = new_epoch;

                // Step 3: register symbol name.
                if (!local_registry.register_name(hpx::launch::sync))
                {
                    replace_stale_name(local_registry);
                }

                // A test may make the initialization fail here, see
                // hpx::supervision::testing::set_init_hook_for_testing().
                run_init_hook();

                // Step 4: single reactive discover_and_join() pass over the
                // localities the discovery policy selects. Peers may join
                // this locality from here on, keep it from looking silent to
                // them while the pass runs (see pulse_while_initializing()).
                // The pulse ends before the pass's result is used, and so
                // before heartbeat_loop() takes over, also if the pass
                // throws.
                {
                    std::atomic<bool> stop_pulse{false};
                    hpx::future<void> pulse = hpx::async([&stop_pulse, here,
                                                             new_epoch]() {
                        pulse_while_initializing(stop_pulse, here, new_epoch);
                    });
                    auto end_pulse =
                        hpx::experimental::scope_exit([&]() noexcept {
                            // Relaxed, see pulse_while_initializing().
                            stop_pulse.store(true, std::memory_order_relaxed);
                            pulse.wait();
                        });

                    joined = discover_and_join(local_registry, params.discovery,
                        params.discovery_timeout);
                }

                // Success: install the pair for finalize() and is_initialized()
                // to observe.
                {
                    std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                    ds.registry_ = HPX_MOVE(local_registry);
                }
            },
            [&](std::exception_ptr const& e) {
                // Step 5: unregister both names, best-effort.
                hpx::error_code ec1(hpx::throwmode::lightweight);
                local_registry.unregister_name(hpx::launch::sync, ec1);

                // Step 6: end the epoch of this cycle with event::failed,
                // best-effort. Peers may have joined this locality while the
                // discovery pass ran (its name was registered then), and their
                // observers saw event::started. Without a terminal event they
                // would only notice that this cycle is over once their failure
                // detection finds it silent. (The pulse has ended by now, so
                // no event::started follows this one; a later init() starts a
                // new, higher epoch.)
                //
                // Published in the background, like the events of finalize()
                // (publish_event_tracked(), which the asynchronous
                // publish_event() uses as well): recorded right here, and
                // delivered behind the events published in the background
                // before it. The event::started of this cycle may be one of
                // them: a synchronous event::started that opens a new epoch
                // while the event::completed of the previous cycle is still
                // being delivered goes into the background as well (see
                // supervision_manager::publish_and_notify()). Published
                // synchronously, event::failed would overtake both: an
                // observer would get the end of this epoch before its start,
                // and then drop that start as outdated, and a registry that
                // mirrors this locality would miss the end of the previous
                // cycle. Nothing waits for the observers here.
                if (started_epoch != 0)
                {
                    hpx::detail::try_catch_exception_ptr(
                        [&]() {
                            static_cast<void>(
                                hpx::supervision::get_supervision_manager()
                                    .publish_event_tracked(here,
                                        hpx::supervision::event::failed,
                                        started_epoch));
                        },
                        [](std::exception_ptr const&) {});
                }

                // Step 7: refuse new observers and joins again if a finalize()
                // had refused them before, see above: the lifecycle goes back
                // to uninitialized, where a finalize() is a no-op that
                // wouldn't close them anymore.
                if (was_refusing)
                {
                    ds.refusing_joins_.store(true, std::memory_order_relaxed);

                    hpx::error_code ec2(hpx::throwmode::lightweight);
                    hpx::supervision::get_supervision_manager()
                        .refuse_new_observers(true, ec2);
                }

                std::rethrow_exception(e);
            });
        return joined;
    }

    // Tells the given peers that this locality's registry is registered and
    // its supervision runtime is active, see announce_to_peers().
    void announce_to_peers(
        std::vector<hpx::supervision::discovered_peer> const& peers);

    // Whether this locality has started to shut down. The background loops
    // below run until they are stopped, and a locality's application doesn't
    // necessarily call finalize() (a connecting worker can't know when the
    // application ends). The runtime, however, waits for all HPX threads of a
    // locality to finish before termination detection can succeed, and again
    // before the locality stops. The loops therefore end on their own as soon
    // as the runtime reports that this locality is shutting down, which
    // happens before any pre-shutdown function runs. finalize() still works
    // afterwards, it finds the loops ended already.
    bool runtime_is_shutting_down() noexcept
    {
        hpx::runtime const* rt = hpx::get_runtime_ptr();
        if (rt == nullptr || rt->get_state() >= hpx::state::pre_shutdown)
        {
            return true;
        }
        return hpx::supervision::get_supervision_manager().is_shutting_down();
    }

    // See hpx::supervision::testing::set_finalize_hook_for_testing().
    hpx::spinlock finalize_hook_mtx;
    hpx::function<void()> finalize_hook;

    void run_finalize_hook()
    {
        hpx::function<void()> hook;
        {
            std::scoped_lock<hpx::spinlock> l(finalize_hook_mtx);
            hook = finalize_hook;
        }
        if (hook)
        {
            hook();
        }
    }

    // See hpx::supervision::testing::set_silence_probe_hook_for_testing().
    hpx::spinlock silence_probe_hook_mtx;
    hpx::function<void(hpx::id_type const&)> silence_probe_hook;

    void run_silence_probe_hook(hpx::id_type const& peer_locality)
    {
        hpx::function<void(hpx::id_type const&)> hook;
        {
            std::scoped_lock<hpx::spinlock> l(silence_probe_hook_mtx);
            hook = silence_probe_hook;
        }
        if (hook)
        {
            hook(peer_locality);
        }
    }

    bool needs_stopping(std::atomic<bool> const& flag,
        std::memory_order const mo = std::memory_order_relaxed) noexcept
    {
        return flag.load(mo) || !hpx::supervision::is_initialized() ||
            runtime_is_shutting_down();
    }

    // A probe's wait for a hint (see dispatch_state::hints_): its number,
    // 0 for a hint that had come already, and the future that becomes ready
    // with the hint.
    struct hint_wait
    {
        std::uint64_t number = 0;
        hpx::future<void> future;
    };

    hint_wait wait_for_hint(std::uint32_t const locality_id)
    {
        dispatch_state& ds = get_dispatch_state();
        std::lock_guard<hpx::spinlock> l(ds.hints_mtx_);
        auto& h = ds.hints_[locality_id];
        if (h.pending)
        {
            h.pending = false;
            return {0, hpx::make_ready_future()};
        }
        hpx::promise<void> promise;
        hpx::future<void> future = promise.get_future();
        std::uint64_t const number = ++ds.last_hint_wait_;
        h.waiting.emplace_back(number, HPX_MOVE(promise));
        return {number, HPX_MOVE(future)};
    }

    // A probe has ended without its hint: it stops waiting. A hint that has
    // come meanwhile (it took the promise already, or it had come before
    // the wait) is kept for the next probe. The promise is destroyed after
    // the lock is released: it breaks, which runs the continuation of the
    // probe's when_any, which has finished already.
    void stop_waiting_for_hint(
        std::uint32_t const locality_id, std::uint64_t const number)
    {
        hpx::promise<void> promise;
        {
            dispatch_state& ds = get_dispatch_state();
            std::lock_guard<hpx::spinlock> l(ds.hints_mtx_);
            auto const it = ds.hints_.find(locality_id);
            if (it == ds.hints_.end())
            {
                return;    // cleared for a new cycle
            }
            auto& waiting = it->second.waiting;
            auto const w = std::ranges::find(waiting, number,
                &std::pair<std::uint64_t, hpx::promise<void>>::first);
            if (number == 0 || w == waiting.end())
            {
                it->second.pending = true;
                return;
            }
            promise = HPX_MOVE(w->second);
            waiting.erase(w);
        }
    }

    // Takes the hint that a parcelport has lost the given locality: the
    // probes that wait get it, or the next one does. The promises are set
    // without holding the lock: setting them runs the continuations of the
    // probes.
    void take_hint(std::uint32_t const locality_id)
    {
        std::vector<std::pair<std::uint64_t, hpx::promise<void>>> waiting;
        {
            dispatch_state& ds = get_dispatch_state();
            std::lock_guard<hpx::spinlock> l(ds.hints_mtx_);
            auto& h = ds.hints_[locality_id];
            if (h.waiting.empty())
            {
                h.pending = true;
                return;
            }
            waiting.swap(h.waiting);
        }
        for (auto& w : waiting)
        {
            w.second.set_value();
        }
    }

    // Hints left by an earlier cycle say nothing about the next one: cleared
    // by init() before it makes the dispatcher active, while the stop flag
    // of the earlier cycle still refuses new ones (see
    // on_locality_suspected). Destroyed without holding the
    // lock: a promise that wasn't set breaks, which runs what waits for it
    // (a probe of the earlier cycle, which ignores it).
    void clear_hints()
    {
        std::unordered_map<std::uint32_t, dispatch_state::hint> old;
        dispatch_state& ds = get_dispatch_state();
        std::lock_guard<hpx::spinlock> l(ds.hints_mtx_);
        old.swap(ds.hints_);
        // destroyed after the lock_guard: declared before it
    }

    // The handler of parcelset::detail::locality_suspected: a parcelport
    // has lost its connection to the locality, e.g. as its transport's
    // heartbeat has stood still. Failure detection suspects the locality at
    // once (losing_locality, see suspect_peer()) and looks whether it is
    // silent, instead of after its next wait for a terminal event (see
    // failure_detection_loop). The hint only shortens that wait: the peer is
    // fenced only if it is found silent for the same grace period as
    // without it, so a locality that runs on isn't fenced for it, and its
    // next heartbeat clears the suspicion.
    // Invoked on the thread that reports the hint, which may progress a
    // transport: the work is done on an HPX thread of its own.
    void on_locality_suspected(std::uint32_t const locality_id)
    {
        dispatch_state const& ds = get_dispatch_state();
        if (needs_stopping(ds.stop_failure_detection_))
        {
            return;
        }
        LRT_(info).format(
            "supervision failure detection: a parcelport has lost locality "
            "{}, it is suspected and probed at once",
            locality_id);
        hpx::post(&take_hint, locality_id);
    }

    // Active-probing complement to the reactive eviction path (evict_peer/
    // cleanup_peer). While that path fences a peer when its lifecycle observer
    // receives a terminal callback, this loop catches the case where a peer
    // goes silent without ever delivering one (e.g. a hard locality crash where
    // no callback fires).
    //
    // Lifecycle:
    //   - Started as the last step of run_init_sequence()'s success path, after
    //     discover_and_join() returns, so it only ever iterates over peers
    //     already joined and never races initialization.
    //   - Stopped from finalize(): stop_failure_detection_ is flipped and the
    //     owning hpx::future<void> is .get()'d before registry_ is torn down,
    //     since the loop dereferences the registry's shadows while running.
    //
    // Per sweep:
    //   - Snapshots currently-joined, ready, non-evicting peers via
    //     registry_->snapshot_peers() (no new registry state was added for
    //     this: the accessor already existed for this purpose).
    //   - Dispatches await_terminal(...) concurrently (async, not sequential
    //     sync calls) for every peer in the sweep, so an unresponsive peer
    //     doesn't block the detection of others and doesn't multiply the
    //     sweep's total duration by peer count.
    //   - Each dispatch is read against a freshly queried epoch (query_state),
    //     since peer_snapshot itself carries no epoch. query_state() reads
    //     this locality's mirror of the peer's state (see
    //     registry::register_observers()), it does not contact the peer.
    //   - The probe started for a peer (await_terminal() and what follows it,
    //     or a fence after repeated query failures) is kept, by registry
    //     entry (peer locality, join epoch and generation, see probe_key), in
    //     a map that persists across sweeps. A sweep waits
    //     for the probes it started at most poll_timeout (about as long as a
    //     probe of a healthy peer takes; one of a silent peer takes about
    //     twice as long). A probe that is still running after that keeps
    //     running: the following sweeps skip its peer, so a peer is never
    //     probed twice at the same time, and probe it again once it has
    //     finished. A single probe that never finishes (e.g. because
    //     completing the calls to a fenced peer runs continuations that
    //     block) therefore no longer stops the detection for every other
    //     peer. A probe that runs longer than three times poll_timeout is
    //     reported once in the HPX log (warning). Entries of peers that left
    //     the snapshot (or joined again, which makes a new entry) are dropped,
    //     as for the query_state() failure counts; a probe dropped while
    //     still running finishes by itself (see below).
    //
    // Fencing semantics:
    //   - hpx::error::future_cancelled on a peer's await_terminal future means
    //     a genuine timeout: no terminal event arrived under the epoch we
    //     waited on. Before fencing, the epoch captured when the wait was
    //     started is re-confirmed against a fresh query_state() call, since the
    //     target's supervision manager may have erased its recorded state for
    //     this epoch in the interim (e.g. remove_target() ran because the peer
    //     left/rejoined); publishing event::failed against a no-longer- open
    //     epoch would otherwise be rejected as an illegal new-epoch opener. If
    //     the epoch is still confirmed open, we bump and publish event::failed
    //     against *our own local copy* of that peer's shadow only; this loop
    //     only needs the local shadow to reflect failure so future
    //     check_admission()/dispatch_work() calls against it observe the fence.
    //   - hpx::error::stale_state means the epoch was already advanced
    //     (typically the reactive eviction path already fired) - no action
    //     needed.
    //   - Any other outcome is a genuinely delivered terminal event - nothing
    //     to do; the reactive path already handles it.
    //   - A fenced peer would otherwise stay in the registry forever, since
    //     the reactive eviction path only runs for a terminal event the peer
    //     reports itself. The next sweep finds its local copy terminal and
    //     evicts it via registry::evict_fenced(), keeping the fence as a
    //     tombstone. That includes a peer whose probe is still running, as
    //     its fence may have latched while what follows it doesn't finish.
    //     The probe itself never does this, see below.
    //   - Calls to the peer that still wait for a reply when it is fenced are
    //     completed with hpx::error::locality_was_disconnected, see
    //     fence_unresponsive_peer(). If the peer is the root locality, the
    //     application's handler is called next (or the process ends), see
    //     hpx::supervision::set_root_locality_failed_handler().
    //   - check_admission() itself is never called from this loop; it remains
    //     exclusively the caller-side gate inside dispatch_work.hpp.
    //
    // Cancellation/shutdown behavior:
    //   - The outer sweep loop and the per-peer dispatch loop both check
    //     stop_failure_detection_ and is_initialized() before doing any more
    //     work, so a call to finalize() is observed promptly rather than only
    //     between full sweeps.
    //   - The probes of a sweep are waited for in short poll_interval slices
    //     via wait_all_for rather than a single blocking wait_all, so
    //     finalize() is bounded by ~poll_interval, not by poll_timeout (or
    //     default_discovery_timeout), even if a sweep has unresponsive peers
    //     in flight.
    //   - If the stop signal fires mid-sweep, or a probe is still running when
    //     the loop ends, its per-peer continuation is abandoned (not
    //     cancelled): it holds its own reference-counted future shared state,
    //     independent of the map of running probes, so it is still invoked
    //     after this function returns, at the latest when the supervision
    //     manager invalidates all pending waiters as a pre-shutdown step. Each
    //     continuation runs inline (hpx::launch::sync) and returns right away
    //     once the loop was stopped or the runtime is no longer running; only
    //     otherwise is the actual probe launched on a new thread, whose future
    //     the continuation returns, so a peer's entry in the map of running
    //     probes stays pending until its probe has finished, and later sweeps
    //     skip the peer until then. The continuation itself only reads the
    //     stop and lifecycle flags of dispatch_state, which is never destroyed
    //     (see get_dispatch_state()) and therefore outlives the runtime. The
    //     probe only touches a captured-by-value shadow/epoch and calls
    //     publish_event against that local shadow; neither reaches into
    //     dispatch_state's registry_, so they cannot race finalize()'s
    //     teardown. Probe failures are reported through hpx::error_code
    //     throughout (an await_terminal() waiter invalidated at shutdown just
    //     ends the probe without fencing), and anything unexpected ends up in
    //     the returned future rather than escaping its thread. Consequently,
    //     once finalize() has returned no continuation spawns any further
    //     work, and hpx::disconnect()/hpx::stop() may follow right away. A
    //     probe that was launched right before finalize() set the stop flag
    //     may still be in its current grace window after finalize() returns,
    //     though: it no longer fences, and returns at its next stop check (or
    //     as soon as the pre-shutdown invalidation of all waiters ends that
    //     wait).

    void pace_consecutive_sweeps(std::atomic<bool> const& flag,
        std::chrono::milliseconds const& poll_interval)
    {
        constexpr std::chrono::milliseconds stop_check_slice{20};

        auto remaining = poll_interval;
        while (!needs_stopping(flag) && remaining.count() > 0)
        {
            auto const slice = (std::min) (remaining, stop_check_slice);
            hpx::this_thread::sleep_for(slice);
            remaining -= slice;
        }
    }

    // Track query_state failures during executing the failure detection loop.
    struct peer_tracking
    {
        // Registry-level join epoch, used only to detect that the peer left
        // and rejoined (in which case any stale tracking below must reset).
        // This is distinct from the peer's local dispatch lifecycle epoch
        // (state.epoch) that publish_event/await_terminal operate on -
        // conflating the two causes spurious rejoin resets and lets the
        // failure fence be published against the wrong epoch.
        std::uint64_t join_epoch = 0;

        // Last lifecycle epoch (state.epoch) observed from a successful
        // query_state for this peer. Unset until the first successful query;
        // only a value observed this way is valid to fence against.
        std::optional<std::uint64_t> last_lifecycle_epoch;

        std::uint32_t consecutive_query_failures = 0;
    };

    // Result of probing whether a peer is genuinely silent (no new terminal
    // event/heartbeat) or should not be fenced on (either it became active,
    // or the read itself was untrustworthy).
    enum class silence_status : std::uint8_t
    {
        alive_or_unknown,    // don't fence: alive, or read was untrustworthy
        still_silent
    };

    struct silence_probe
    {
        std::uint64_t seq;           // valid when status == still_silent
        std::uint64_t suspicions;    // valid when status == still_silent
        silence_status status;
    };

    // The state this locality mirrors for a peer, together with the number of
    // suspicions this locality has published for it so far (see
    // dispatch_state::suspicions_), read together: no suspicion is published
    // in between.
    struct observed_peer
    {
        hpx::supervision::lifecycle_state state;
        std::uint64_t suspicions = 0;
    };

    observed_peer observe_peer(
        hpx::id_type const& peer_locality, hpx::error_code& ec)
    {
        dispatch_state& ds = get_dispatch_state();

        std::scoped_lock<hpx::mutex> l(ds.suspicions_mtx_);
        observed_peer result{
            .state = hpx::supervision::query_state(peer_locality, ec),
            .suspicions = 0};
        if (auto const it = ds.suspicions_.find(
                hpx::naming::get_locality_id_from_id(peer_locality));
            it != ds.suspicions_.end())
        {
            result.suspicions = it->second;
        }
        return result;
    }

    // await_terminal only unblocks on a terminal event, so a timeout alone
    // does not distinguish "dead" from "alive but only publishing
    // non-terminal events" (e.g. the periodic event::running heartbeat).
    // Re-query and compare event_sequence_number before concluding genuine
    // silence. Callers reuse the returned seq (and suspicions) instead of
    // re-querying.
    //
    // last_seq and last_suspicions were read together (see observe_peer()),
    // in the lifecycle epoch given.
    silence_probe probe_peer_silence(std::uint64_t const last_seq,
        std::uint64_t const last_suspicions, std::uint64_t const epoch,
        hpx::id_type const& locality)
    {
        run_silence_probe_hook(locality);

        // await_terminal only unblocks on a terminal event, so a timeout alone
        // does not distinguish "dead" from "alive but only publishing
        // non-terminal events" (e.g. the periodic event::running heartbeat).
        // Re-query and compare event_sequence_number before concluding genuine
        // failure.
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const [recheck, suspicions] = observe_peer(locality, ec);
        if (ec || recheck.ec)
        {
            // Can't confirm liveness or death right now; don't fence on an
            // untrustworthy read - try again next sweep.
            return {.seq = last_seq,
                .suspicions = last_suspicions,
                .status = silence_status::alive_or_unknown};
        }

        // The peer started a new epoch (which starts its sequence numbers
        // over): it is alive, and there is nothing to fence in the old one.
        if (recheck.epoch != epoch || recheck.event_sequence_number < last_seq)
        {
            return {.seq = last_seq,
                .suspicions = last_suspicions,
                .status = silence_status::alive_or_unknown};
        }

        // Each publication applied to the mirrored state advances its sequence
        // number by one: the peer's events mirrored by the registry, and the
        // suspicions this locality published itself (see
        // suspect_silent_peers()). Only the former are signs of life. Counting
        // the suspicions apart, rather than looking at which event came last,
        // keeps a heartbeat that is followed by a suspicion before this probe
        // looks from being taken for silence: the advance is larger than the
        // number of suspicions then.
        std::uint64_t const advance = recheck.event_sequence_number - last_seq;
        std::uint64_t const suspected = suspicions - last_suspicions;
        if (advance > suspected)
        {
            // The peer itself advanced the sequence number since we started
            // waiting (e.g. a heartbeat pulse) - the peer is alive, just quiet.
            return {.seq = last_seq,
                .suspicions = last_suspicions,
                .status = silence_status::alive_or_unknown};
        }

        // Nothing but suspicions (if anything): go on waiting from the new
        // number, the suspicions must not delay the fence.
        return {.seq = recheck.event_sequence_number,
            .suspicions = suspicions,
            .status = silence_status::still_silent};
    }

    bool stalled_after_grace(std::uint64_t last_seq,
        std::uint64_t last_suspicions,
        hpx::supervision::server::peer_snapshot const& peer,
        std::uint64_t const epoch,
        std::chrono::milliseconds const& poll_timeout)
    {
        constexpr int max_consecutive_silent_windows = 3;

        // Each retry should only wait long enough to observe a fresh
        // heartbeat/terminal event, not the full detection window - otherwise
        // fencing is delayed by up to max_consecutive_silent_windows *
        // poll_timeout instead of one detection window. At least a
        // millisecond, so that each window waits at all.
        auto const grace_interval =
            (std::max) (poll_timeout / max_consecutive_silent_windows,
                std::chrono::milliseconds(1));

        dispatch_state const& ds = get_dispatch_state();

        for (int attempt = 0; attempt < max_consecutive_silent_windows;
            ++attempt)
        {
            // A probe posted just before finalize() stopped the loop must not
            // keep going (or fence) once it did; bail out between grace
            // windows.
            if (needs_stopping(ds.stop_failure_detection_))
                return false;

            auto const [seq, suspicions, status] = probe_peer_silence(
                last_seq, last_suspicions, epoch, peer.peer_locality);
            if (status == silence_status::alive_or_unknown)
                return false;

            last_seq = seq;
            last_suspicions = suspicions;

            hpx::error_code ec2(hpx::throwmode::lightweight);
            hpx::supervision::await_terminal(hpx::launch::sync,
                peer.peer_locality, epoch, grace_interval, ec2);

            if (!ec2)
            {
                // peer became responsive during the grace window
                return false;
            }
            if (get_error(ec2) != hpx::error::future_cancelled &&
                !hpx::parcelset::is_locality_lost_error(ec2))
            {
                // peer became responsive during the grace window
                return false;
            }

            // still silent -> loop again for one more grace
        }

        // The last grace window may have ended after finalize() stopped the
        // loop, check again before the final probe (and the caller's fence).
        if (needs_stopping(ds.stop_failure_detection_))
            return false;

        // Close the observation gap left by the loop above.
        auto const [final_seq, final_suspicions, final_status] =
            probe_peer_silence(
                last_seq, last_suspicions, epoch, peer.peer_locality);
        return final_status == silence_status::still_silent;
    }

    // Fence an unresponsive peer locally, and handle its loss: complete the
    // calls that still wait for a reply from it and end the migrations it
    // has started (see parcelset::detail::locality_lost). If the peer
    // crashed, nothing else would. Must be used only if this locality found
    // the peer to be unresponsive. A peer that reports event::failed itself
    // is alive and may still reply.
    void fence_unresponsive_peer(
        hpx::id_type const& peer_locality, std::uint64_t const epoch)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const result = hpx::supervision::publish_event(
            peer_locality, hpx::supervision::event::failed, epoch, ec);

        // Not applied: the peer has completed or entered a new epoch meanwhile.
        if (ec || result != hpx::supervision::publish_result::applied)
        {
            return;
        }

        // publish_event() runs the observers of the fence before it returns,
        // and these may take a while. Failure detection evicts the fenced
        // peer meanwhile, and the peer may have been joined again since
        // (registry::join() then starts a new epoch on its local state). The
        // calls to the peer are tracked by locality only, so abandoning them
        // now would fail the calls made to the peer that joined again as
        // well. Abandon them only if the local state still holds this fence.
        // A join between this check and the abandon below starts a later
        // epoch, and locality_lost ignores the loss of this one then. A peer
        // that joined again isn't reported as lost either.
        hpx::error_code ec_recheck(hpx::throwmode::lightweight);
        auto const state =
            hpx::supervision::query_state(peer_locality, ec_recheck);
        if (ec_recheck || state.epoch != epoch ||
            state.last_event != hpx::supervision::event::failed)
        {
            return;
        }

        // If the peer is the root locality (locality 0), this locality can't
        // do anything useful anymore: let the application react, or end the
        // process (see set_root_locality_failed_handler()). Done on leaving
        // this function, after the calls below were abandoned, so that no
        // call to locality 0 is left waiting for a reply. They are completed
        // on threads of their own (see abandon_outstanding_calls), which may
        // run only after the handler has started: waiting for them here would
        // also wait for their continuations, which may run arbitrary code.
        auto const report = hpx::experimental::scope_exit([&]() {
            hpx::supervision::detail::on_peer_fenced(peer_locality, epoch);
        });

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // Records the peer as lost, ends the migrations it takes part in,
        // and abandons the calls still waiting for it (unless it has joined
        // again in a later epoch since the check).
        hpx::parcelset::detail::locality_lost(
            hpx::naming::get_locality_id_from_id(peer_locality), epoch);
#endif
    }

    // Publishes event::losing_locality, as a suspicion, on the state this
    // locality mirrors for each of the given peers that has missed two
    // heartbeat intervals: nothing was mirrored for it for that long. One
    // missed interval is not enough, a heartbeat often arrives a little late.
    // The fence follows as before, once the peer has been silent for about
    // two failure-detection timeouts (eight intervals, see
    // stalled_after_grace()), and this doesn't change when it comes: the
    // probes don't take the suspicion for a sign of life (see
    // probe_peer_silence()).
    //
    // The observers of the mirrored state are told (see the publication
    // below): they learn that the peer is suspected before it is fenced, so
    // they can stop handing it new work early. Dispatch to it is still admitted
    // (check_admission() fences terminal states only): the peer may only be
    // late. Its next heartbeat in the same epoch clears the suspicion
    // (losing_locality -> running), and a peer that leaves normally after
    // all ends with completed (losing_locality -> completed); the observers
    // get both.
    //
    // Only peers that are running (or suspending) are suspected: their
    // heartbeat publishes event::running, which clears the suspicion. A peer
    // that is still initializing pulses event::started (see
    // pulse_while_initializing()), which can't follow losing_locality; it is
    // fenced without a suspicion if it goes silent. Neither is this locality
    // itself (a registry may join its own locality): its state is its own,
    // published to all of its observers, not a mirror.
    //
    // Called by failure_detection_loop() at the start of each sweep and
    // every poll_interval while it waits for its probes. It only reads and
    // writes the local mirrors and doesn't wait for the observers, so it
    // never holds up the detection.
    //
    // Each suspicion that is applied is counted (see
    // dispatch_state::suspicions_), so that the probes can tell it apart from
    // the peer's own events, which advance the sequence number of the
    // mirrored state as well. The count is updated together with the
    // publication, under suspicions_mtx_, which the probes take to read the
    // state and the count.
    //
    // The suspicion is published only if the state it was decided on is
    // still current (same epoch and sequence number) right before the
    // publication. A known limit remains: the supervision manager has no
    // conditional publication, so a heartbeat mirrored between that check
    // and the publication is still overwritten by the suspicion, and the
    // observers see the peer suspected until its next heartbeat clears it,
    // one heartbeat interval later. The probes are not misled by it, they
    // count the heartbeat all the same.
    //
    // A parcelport's hint that it has lost a peer (see on_locality_suspected)
    // suspects the peer the same way, without waiting for the two heartbeat
    // intervals first (see suspect_peer()).
    //
    // Suspects the given peer if its state mirrored here hasn't changed for
    // at least `silence`, as described above. Returns whether the suspicion
    // was published. `reason` ends the log message.
    bool suspect_peer(hpx::id_type const& peer_locality,
        std::chrono::steady_clock::duration const silence, char const* reason)
    {
        dispatch_state& ds = get_dispatch_state();

        // see above
        std::scoped_lock<hpx::mutex> l(ds.suspicions_mtx_);

        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(peer_locality, ec);
        if (ec || state.ec ||
            (state.last_event != hpx::supervision::event::running &&
                state.last_event != hpx::supervision::event::suspending))
        {
            return false;
        }

        if (std::chrono::steady_clock::now() - state.timestamp < silence)
        {
            return false;
        }

        // Still the state checked above? A heartbeat may have been
        // mirrored meanwhile (see above for the window that remains).
        {
            hpx::error_code ec_current(hpx::throwmode::lightweight);
            auto const current =
                hpx::supervision::query_state(peer_locality, ec_current);
            if (ec_current || current.ec || current.epoch != state.epoch ||
                current.event_sequence_number != state.event_sequence_number)
            {
                return false;
            }
        }

        // Published with the asynchronous publish_event(): for this
        // locality it records the suspicion in this thread, before it
        // returns, and notifies the observers in the background, so a
        // stuck observer can't hold up the detection. The observers get
        // the suspicion, and the change that clears it (running or
        // completed, mirrored by the registry the same way, see
        // server::registry::register_observers()), in the order they were
        // recorded. The fence (failed, published by fence_unresponsive_peer()
        // with the synchronous publish_event()) is not ordered against
        // them.
        //
        // Best effort: a publication that fails (e.g. the peer was fenced
        // or left meanwhile, which makes the transition invalid) is no
        // suspicion.
        hpx::error_code ec_publish(hpx::throwmode::lightweight);
        auto const result = hpx::detail::try_catch_exception_ptr(
            [&]() {
                return hpx::supervision::publish_event(hpx::find_here(),
                    peer_locality, hpx::supervision::event::losing_locality,
                    state.epoch)
                    .get(ec_publish);
            },
            [](std::exception_ptr const&) {
                return hpx::supervision::publish_result::stale_epoch;
            });
        if (ec_publish || result != hpx::supervision::publish_result::applied)
        {
            return false;
        }

        // counted for the probes, see above
        std::uint32_t const peer_id =
            hpx::naming::get_locality_id_from_id(peer_locality);
        ++ds.suspicions_[peer_id];

        LRT_(info).format(
            "supervision failure detection: locality {} {}, it is suspected "
            "(losing_locality)",
            peer_id, reason);
        return true;
    }

    void suspect_silent_peers(
        std::vector<hpx::supervision::server::peer_snapshot> const& peers)
    {
        auto const silence = 2 * current_heartbeat_interval();
        std::uint32_t const here = hpx::get_locality_id();

        for (auto const& peer : peers)
        {
            if (hpx::naming::get_locality_id_from_id(peer.peer_locality) ==
                here)
            {
                continue;
            }
            suspect_peer(peer.peer_locality, silence,
                "has missed two heartbeat intervals");
        }
    }

    // A probe (or fence) still running for a peer, see failure_detection_loop.
    struct running_probe
    {
        hpx::shared_future<void> done;
        std::chrono::steady_clock::time_point started;

        // whether it was reported as taking too long already
        bool reported = false;
    };

    // Identifies the registry entry a probe was started for: the peer, its
    // join epoch, and the generation of the entry (see
    // server::peer_snapshot). A peer that left and joined again is another
    // entry, whose probe is independent of the one for the earlier entry.
    // That holds even if it joined again at the same join epoch, which the
    // generation tells apart: a probe of the earlier entry that is still
    // running must not keep the new entry from being probed.
    using probe_key = std::tuple<hpx::id_type, std::uint64_t, std::uint64_t>;

    probe_key make_probe_key(
        hpx::supervision::server::peer_snapshot const& peer)
    {
        return {peer.peer_locality, peer.join_epoch, peer.generation};
    }

    // The probes still running, by registry entry, see probe_key.
    using running_probes = std::map<probe_key, running_probe>;

    // Waits for the probes started by the current sweep, at most until
    // deadline, in poll_interval slices, so that finalize() is noticed
    // promptly.
    // Suspects the peers that went silent meanwhile in each slice (see
    // suspect_silent_peers()): a sweep may wait for its probes for a whole
    // poll_timeout, longer than the two heartbeat intervals after which a
    // peer is suspected.
    void wait_for_probes(dispatch_state const& ds,
        std::vector<hpx::shared_future<void>> const& started,
        std::chrono::steady_clock::time_point const deadline,
        std::chrono::milliseconds const& poll_interval,
        std::vector<hpx::supervision::server::peer_snapshot> const& peers)
    {
        while (!needs_stopping(ds.stop_failure_detection_))
        {
            suspect_silent_peers(peers);

            auto const now = std::chrono::steady_clock::now();
            if (now >= deadline)
            {
                return;
            }

            auto const slice =
                (std::min) (std::chrono::duration_cast<
                                std::chrono::nanoseconds>(deadline - now),
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        poll_interval));
            // A wait that times out leaves continuations attached to the
            // futures that are not ready yet, and these refer to the
            // container they were given (see wait_all_for()). The probes
            // outlive this sweep, the container `started` does not, so each
            // wait is given a copy of its own, which it keeps alive for as
            // long as it needs it. The copies only hold references to the
            // probes' shared states. Whether a probe failed doesn't matter
            // here (the probes report their failures themselves), so the
            // variant that does not rethrow is used.
            if (hpx::wait_all_for_nothrow(
                    slice, std::vector<hpx::shared_future<void>>(started))
                    .status != hpx::future_status::timeout)
            {
                return;
            }
        }
    }

    void failure_detection_loop()
    {
        constexpr std::chrono::milliseconds poll_interval{200};
        constexpr std::uint32_t max_consecutive_query_failures = 3;

        // A probe of a healthy peer lasts about poll_timeout (await_terminal()
        // waits that long for a terminal event), one of a silent peer about
        // twice as long (plus the grace windows, see stalled_after_grace()).
        // One that takes much longer than that is stuck, see below.
        constexpr int stuck_probe_factor = 3;

        dispatch_state& ds = get_dispatch_state();

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // A parcelport that loses a peer tells failure detection (see
        // on_locality_suspected). Handlers can't be removed: added once per
        // process, it does nothing while detection doesn't run. Without
        // networking there is no parcelport to tell.
        static std::once_flag suspected_handler_added;
        std::call_once(suspected_handler_added, [] {
            hpx::parcelset::detail::add_locality_suspected_handler(
                &on_locality_suspected);
        });
#endif

        // Consecutive query_state failure count per peer. Persists across
        // sweeps (unlike everything else in this loop) so a peer that is
        // genuinely unreachable - not just transiently slow - can be
        // distinguished from a one-off blip and eventually fenced, instead of
        // perpetually deferring judgment via continue/return.
        std::unordered_map<hpx::id_type, peer_tracking> query_failures;

        // The probes and fences that haven't finished yet. Persists across
        // sweeps as well: a sweep waits for its probes for a limited time
        // only, so a probe that does not finish (e.g. because completing the
        // calls to a fenced peer runs continuations that block) cannot stop
        // the detection for all other peers. A peer whose probe is still
        // running is not probed again before it has finished.
        running_probes probes;

        // Not running anymore: no sweep in flight (for tests).
        auto clear_in_flight = hpx::experimental::scope_exit([&]() {
            ds.sweep_in_flight_.store(false, std::memory_order_release);
        });

        // Outer loop: keep polling as long as we haven't been asked to stop and
        // the dispatcher is still in the "active" state. is_initialized()
        // guards against racing finalize() that's already in progress.
        while (!needs_stopping(
            ds.stop_failure_detection_, std::memory_order_acquire))
        {
            auto const poll_timeout = current_failure_detection_poll_timeout();

            // Snapshot of currently-joined, ready, non-evicting peers. Uses the
            // sync overload so this call blocks inline rather than returning a
            // future we'd have to chain off of.
            hpx::error_code peers_ec(hpx::throwmode::lightweight);
            auto const peers =
                ds.registry_.snapshot_peers(hpx::launch::sync, peers_ec);
            if (peers_ec)
            {
                // A transient failure here (e.g. registry AGAS lookup hiccup)
                // must not terminate the detection loop retry on the next sweep
                hpx::this_thread::sleep_for(poll_interval);
                continue;
            }

            // Forget the probes that finished, and the ones of peers that are
            // not in the snapshot anymore (evicted, departed, or joined again,
            // see probe_key), as query_failures does below. A probe
            // that is forgotten while still running is left to finish by
            // itself: its future owns everything it needs (see the comment
            // above this function).
            auto const now = std::chrono::steady_clock::now();
            for (auto it = probes.begin(); it != probes.end(); /**/)
            {
                auto const& [key, probe] = *it;
                bool const still_present = std::ranges::any_of(peers,
                    [&](auto const& p) { return make_probe_key(p) == key; });
                if (!still_present || probe.done.is_ready())
                {
                    it = probes.erase(it);
                    continue;
                }

                // Report a probe that is stuck, once: the peer is not probed
                // again before it finished.
                if (!it->second.reported &&
                    now - probe.started > stuck_probe_factor * poll_timeout)
                {
                    it->second.reported = true;
                    LRT_(warning).format(
                        "supervision failure detection: probing locality {} "
                        "(join epoch {}) has not finished after {} ms, the "
                        "locality is not probed again before it finished",
                        hpx::naming::get_locality_id_from_id(std::get<0>(key)),
                        std::get<1>(key),
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            now - probe.started)
                            .count());
                }
                ++it;
            }

            // Suspect the peers that have missed two heartbeat intervals,
            // before probing them (see suspect_silent_peers()).
            suspect_silent_peers(peers);

            // the probes started by this sweep
            std::vector<hpx::shared_future<void>> started;
            started.reserve(peers.size());

            auto const start_probe = [&](auto const& peer,
                                         hpx::future<void>&& f) {
                hpx::shared_future<void> sf = f.share();
                started.push_back(sf);
                probes.insert_or_assign(make_probe_key(peer),
                    running_probe{.done = HPX_MOVE(sf),
                        .started = std::chrono::steady_clock::now(),
                        .reported = false});
            };

            for (auto const& peer : peers)
            {
                if (needs_stopping(ds.stop_failure_detection_))
                    break;

                // The probe started for this peer by an earlier sweep is
                // still running, it decides (and fences) by itself. Its fence
                // may have latched already, though, while what follows the
                // fence (its observers, completing the calls to the peer)
                // doesn't finish. Evict the peer then, as below for a peer
                // whose probe has finished, so that snapshot_peers() stops
                // listing it. evict_fenced() checks the entry's generation
                // and the terminal state again by itself.
                if (probes.contains(make_probe_key(peer)))
                {
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    auto const state =
                        hpx::supervision::query_state(peer.peer_locality, ec);
                    if (!ec && hpx::supervision::is_terminal(state.last_event))
                    {
                        ds.registry_.evict_fenced(
                            peer.peer_locality, peer.generation);
                        query_failures.erase(peer.peer_locality);
                    }
                    continue;
                }

                // peer_snapshot carries no epoch of its own. This reads this
                // locality's mirror of the peer's state (kept up to date by
                // the registry's observer), it does not contact the peer.
                // Read together with the suspicions published for the peer
                // so far, the starting point of the probe below (see
                // probe_peer_silence()).
                hpx::error_code ec(hpx::throwmode::lightweight);
                observed_peer const observed =
                    observe_peer(peer.peer_locality, ec);
                auto const& state = observed.state;

                auto [it, _] = query_failures.try_emplace(peer.peer_locality,
                    peer_tracking{.join_epoch = peer.join_epoch,
                        .last_lifecycle_epoch = std::nullopt,
                        .consecutive_query_failures = 0});
                auto& [join_epoch, last_lifecycle_epoch, failures] = it->second;

                // A pre-existing tracking entry from an earlier join epoch
                // (e.g. the peer left and rejoined) must not carry over its
                // stale failure count or lifecycle epoch.
                if (join_epoch != peer.join_epoch)
                {
                    join_epoch = peer.join_epoch;
                    last_lifecycle_epoch = std::nullopt;
                    failures = 0;
                }

                if (ec)
                {
                    // Genuine query failure (transport/RPC error): the peer may
                    // be unreachable. Guard against sustained unreachability
                    // with a best-effort fence attempt once the threshold is
                    // hit - if the peer is genuinely gone, this publish may
                    // itself fail, which is fine: reactive eviction/registry
                    // cleanup is the fallback for that case.
                    if (++failures >= max_consecutive_query_failures)
                    {
                        // Only fence if a valid lifecycle epoch has ever been
                        // observed for this peer - otherwise there is no epoch
                        // to fence against and the publish would be rejected as
                        // an invalid transition anyway.
                        if (last_lifecycle_epoch.has_value())
                        {
                            // On a thread of its own: completing the calls may
                            // run arbitrary continuations.
                            start_probe(peer,
                                hpx::async(&fence_unresponsive_peer,
                                    peer.peer_locality, *last_lifecycle_epoch));
                        }
                        query_failures.erase(peer.peer_locality);
                    }
                    continue;
                }

                // A local state that already latched a terminal event means an
                // earlier sweep fenced the peer (a peer that reports its own
                // terminal event is evicted by the registry right away), so
                // there is nothing left to detect. Evict it, keeping the fence
                // in place, so snapshot_peers() stops listing it. This is done
                // here rather than by the probe that fenced it, since only
                // this loop may touch registry_ (see above). Checked before
                // state.ec, which is also set if recording the failure
                // reported an error.
                if (hpx::supervision::is_terminal(state.last_event))
                {
                    ds.registry_.evict_fenced(
                        peer.peer_locality, peer.generation);
                    query_failures.erase(peer.peer_locality);
                    continue;
                }

                if (state.ec)
                {
                    // The peer's own supervision manager is alive and reachable
                    // but has not recorded any lifecycle state for this
                    // target/epoch yet (e.g. it just rejoined and hasn't
                    // published `started`). There is no epoch open to fence,
                    // and attempting `event::failed` here is guaranteed to be
                    // rejected as an invalid transition (bad_parameter). Treat
                    // this as a no-op/reset rather than accumulating toward a
                    // fence.
                    failures = 0;
                    continue;
                }

                // update failure tracking
                last_lifecycle_epoch = state.epoch;
                failures = 0;

                constexpr auto publish_failed_event =
                    [](hpx::id_type const& peer_locality,
                        std::uint64_t const epoch) {
                        // No progress since the wait started: genuine stall. Before
                        // fencing, re-confirm the target still has *this* epoch
                        // open - remove_target() on the peer may have erased its
                        // states_ entry in the interim (e.g. the peer
                        // left/rejoined), in which case a `failed` fence would be
                        // rejected as an illegal new-epoch opener. Treat that as a
                        // no-op, mirroring the state.ec branch above.
                        hpx::error_code ec_check(hpx::throwmode::lightweight);
                        auto const recheck = hpx::supervision::query_state(
                            peer_locality, ec_check);
                        if (ec_check || recheck.ec || recheck.epoch != epoch)
                            return;

                        // No progress since the wait started: genuine
                        // stall. Fence locally only, never touch the peer's
                        // own registry.
                        fence_unresponsive_peer(peer_locality, epoch);
                    };

                auto cont = [publish_failed_event, peer, epoch = state.epoch,
                                seq = state.event_sequence_number,
                                suspicions = observed.suspicions,
                                poll_timeout](auto&& f) {
                    hpx::detail::try_catch_exception_ptr<hpx::exception>(
                        [&]() {
                            // success: real terminal event delivered
                            f.get();
                        },
                        [&](hpx::exception const& e) {
                            if (e.get_error() != hpx::error::future_cancelled &&
                                !hpx::parcelset::is_locality_lost_error(e))
                            {
                                return;
                            }

                            if (!stalled_after_grace(
                                    seq, suspicions, peer, epoch, poll_timeout))
                            {
                                return;    // not stalled (yet)
                            }

                            publish_failed_event(peer.peer_locality, epoch);
                        },
                        [&](std::exception_ptr const& ep) {
                            // Unanticipated failure mode (not an
                            // hpx::exception): report it rather than silently
                            // discarding it, and only fence if the same
                            // stalled/disconnected condition as the typed
                            // branch can be confirmed - an unrelated exception
                            // must not by itself cause an incorrect peer fence.
                            hpx::report_error(ep);

                            if (!stalled_after_grace(
                                    seq, suspicions, peer, epoch, poll_timeout))
                            {
                                return;    // not stalled (yet)
                            }

                            publish_failed_event(peer.peer_locality, epoch);
                        });
                };

                // Run inline and only spawn a thread for the probe while it can
                // still matter: the waiter may be resolved long after this loop
                // was stopped, possibly while the runtime is already shutting
                // down, where hpx::launch::async would fail to register the
                // continuation's thread. Returning the probe's future (which
                // .then() unwraps) keeps this peer's entry in `probes` pending
                // until the probe has finished.
                auto guarded_cont =
                    [&ds, cont = HPX_MOVE(cont)](
                        hpx::future<hpx::supervision::lifecycle_state>
                            f) mutable -> hpx::future<void> {
                    if (needs_stopping(ds.stop_failure_detection_) ||
                        !hpx::is_running())
                    {
                        return hpx::make_ready_future();
                    }
                    return hpx::async(HPX_MOVE(cont), HPX_MOVE(f));
                };

                // A peer that a parcelport has lost (see
                // on_locality_suspected), before or while the probe waits
                // for a terminal event: it is suspected right away (see
                // suspect_peer()), and whether it is silent is looked at
                // right away, for the same grace period as after the wait.
                // The silence counts from now: the heartbeats that arrived
                // since the probe started (before the peer died, if it did)
                // would make it look alive otherwise. The state and the
                // suspicions are read after the suspicion, together (see
                // observe_peer()), so the probe doesn't take the suspicion
                // for a sign of life.
                auto suspected_cont = [publish_failed_event, peer,
                                          epoch = state.epoch, poll_timeout]() {
                    suspect_peer(peer.peer_locality,
                        std::chrono::steady_clock::duration::zero(),
                        "was lost by a parcelport");

                    hpx::error_code ec(hpx::throwmode::lightweight);
                    auto const now = observe_peer(peer.peer_locality, ec);
                    if (ec || now.state.ec || now.state.epoch != epoch)
                    {
                        return;
                    }
                    if (stalled_after_grace(now.state.event_sequence_number,
                            now.suspicions, peer, epoch, poll_timeout))
                    {
                        publish_failed_event(peer.peer_locality, epoch);
                    }
                };

                // Whichever comes first: the wait for a terminal event, or
                // the hint. The wait that loses goes on by itself and
                // ends after poll_timeout, and nothing waits for it.
                std::uint32_t const peer_id =
                    hpx::naming::get_locality_id_from_id(peer.peer_locality);
                hint_wait hint = wait_for_hint(peer_id);
                auto either = [&ds, peer_id, hint_number = hint.number,
                                  guarded_cont = HPX_MOVE(guarded_cont),
                                  suspected_cont = HPX_MOVE(suspected_cont)](
                                  auto&& any) mutable -> hpx::future<void> {
                    auto result = any.get();
                    if (result.index == 0)
                    {
                        // ended without the hint (see above)
                        stop_waiting_for_hint(peer_id, hint_number);
                        return guarded_cont(
                            HPX_MOVE(hpx::get<0>(result.futures)));
                    }

                    // A hint of an earlier cycle is broken (its promise
                    // went with clear_hints()), it says nothing.
                    if (hpx::get<1>(result.futures).has_exception() ||
                        needs_stopping(ds.stop_failure_detection_) ||
                        !hpx::is_running())
                    {
                        return hpx::make_ready_future();
                    }
                    return hpx::async(HPX_MOVE(suspected_cont));
                };

                start_probe(peer,
                    hpx::when_any(
                        hpx::supervision::await_terminal(
                            peer.peer_locality, state.epoch, poll_timeout),
                        HPX_MOVE(hint.future))
                        .then(hpx::launch::sync, HPX_MOVE(either)));
            }

            // Testing support: mark the sweep in flight while probes run
            ds.sweep_in_flight_.store(
                !probes.empty(), std::memory_order_release);

            // Wait for the probes of this sweep, but at most poll_timeout:
            // a probe of a healthy peer takes about that long. One that takes
            // longer keeps running, and its peer is skipped by the next
            // sweeps until it has finished, while all other peers are probed
            // again. Polled in short slices so that the stop flag is rechecked
            // every poll_interval.
            wait_for_probes(ds, started,
                std::chrono::steady_clock::now() + poll_timeout, poll_interval,
                peers);

            ds.sweep_in_flight_.store(
                std::ranges::any_of(probes,
                    [](auto const& entry) {
                        return !entry.second.done.is_ready();
                    }),
                std::memory_order_release);

            // Do not spin: pace consecutive sweeps even when the batch resolves
            // immediately (or is empty).
            pace_consecutive_sweeps(ds.stop_failure_detection_, poll_interval);

            // Prune entries for peers no longer present in the current snapshot
            // (evicted/departed), otherwise this map grows unboundedly over the
            // process lifetime.
            for (auto it = query_failures.begin(); it != query_failures.end();
                /**/)
            {
                bool const still_present =
                    std::ranges::any_of(peers, [&](auto const& p) {
                        return p.peer_locality == it->first;
                    });
                it = still_present ? std::next(it) : query_failures.erase(it);
            }
        }
    }

    // Binds this locality's registry name (see registry_name()) to
    // local_registry again if the name is missing, i.e. not bound to anything.
    //
    // Why: a locality that fences this one may remove the name for the whole
    // cluster (see server::registry::unregister_lost_peer_name()). It does
    // that if this locality doesn't answer the requests that unregister its
    // observers here, which also happens if only the connection between the
    // two localities broke while this locality is alive. Other localities
    // could then no longer discover this one, and nothing else would ever
    // bring the name back. Only the owner of the name can tell that it is
    // still alive, so it repairs the name itself; a locality that is really
    // lost doesn't, and its name stays removed.
    //
    // Called from heartbeat_loop() only, on a thread of its own, and never
    // twice at the same time. The heartbeat loop waits for a running call to
    // finish before it returns, and finalize() joins the heartbeat loop
    // before it unregisters the name, so no call can bind the name again
    // after finalize() removed it.
    void repair_registry_name(hpx::supervision::registry const& local_registry)
    {
        dispatch_state const& ds = get_dispatch_state();

        // Same name as registry::register_name() uses in run_init_sequence().
        std::string const name = hpx::supervision::registry_name(
            hpx::naming::get_locality_id_from_id(local_registry.get_id()));

        // One lookup, answered by locality 0 which keeps all registry names.
        // An unregistered name resolves to an invalid id. If the lookup
        // failed, nothing is known, try again on the next heartbeat.
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::id_type const bound =
            hpx::agas::resolve_name(hpx::launch::sync, name, ec);
        if (ec || bound)
        {
            // Bound: normally to local_registry. Should it be bound to
            // anything else, it is left alone as well: this never takes a
            // name away from another component.
            return;
        }

        // finalize() may have started while the name was looked up. It
        // removes the name only after this function has returned (see
        // above), but a finalizing locality must not even try to bind the
        // name again. Acquire pairs with the release stores of the stop flag
        // in finalize() and stop_background_loops().
        if (needs_stopping(ds.stop_heartbeat_, std::memory_order_acquire))
        {
            return;
        }

        // AGAS binds a name only if it is not bound yet (or bound to the same
        // id already), atomically on locality 0. Should another component
        // have bound the name since the lookup above, this fails and leaves
        // that binding alone. Should a fencing locality remove the name again
        // right after this (a removal that was sent before this call and
        // arrives late), the next heartbeat repairs it again.
        hpx::error_code ec_register(hpx::throwmode::lightweight);
        if (hpx::agas::register_name(hpx::launch::sync, name,
                local_registry.get_id(), ec_register) &&
            !ec_register)
        {
            LRT_(info).format(
                "supervision heartbeat: registered the registry name {} "
                "again, it had been removed (presumably by a locality that "
                "fenced this one)",
                name);
        }
    }

    // Periodically republishes event::running against this locality so
    // failure_detection_loop() on peers observes a moving
    // event_sequence_number/ timestamp even when no work is being dispatched.
    // Started/stopped the same way failure_detection_loop() is: last step of
    // run_init_sequence()'s success path, joined by finalize() before registry_
    // teardown.
    //
    // Each pulse also checks that this locality's registry name is still
    // bound, and binds it again if it was removed (see
    // repair_registry_name()). The check costs one AGAS lookup (at locality
    // 0) per heartbeat interval, which is a quarter of the failure-detection
    // poll timeout (15 s by default), so there is no need to check less
    // often than every pulse, and a removed name is back within about one
    // interval. The check runs on a thread of its own, so that a slow lookup
    // never delays the pulses (peers would fence this locality if the pulses
    // stopped); a pulse skips the check while the previous one still runs.
    void heartbeat_loop()
    {
        dispatch_state& ds = get_dispatch_state();

        // The name check started last, see repair_registry_name().
        hpx::future<void> name_check;

        // Starts a name check unless the previous one is still running.
        auto check_registry_name = [&]() {
            if (name_check.valid() && !name_check.is_ready())
            {
                return;
            }

            hpx::supervision::registry local_registry;
            {
                std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                local_registry = ds.registry_;
            }
            if (!local_registry)
            {
                return;    // torn down concurrently by finalize()
            }

            // The outcome is not needed (the check reports nothing back), a
            // failure is retried on the next pulse.
            name_check =
                hpx::async(&repair_registry_name, HPX_MOVE(local_registry));
        };

        // Wait for a name check still running before returning: finalize()
        // unregisters the name once this loop returned, and a check that
        // binds it after that would leave a stale name behind.
        auto wait_for_name_check = hpx::experimental::scope_exit([&]() {
            if (name_check.valid())
            {
                name_check.wait();
            }
        });

        auto publish_pulse = [&]() {
            {
                std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                if (!ds.registry_)
                    return false;    // torn down concurrently by finalize(); retry
            }

            auto const epoch = ds.epoch_.load(std::memory_order_acquire);

            // Best-effort: a transient failure here must never kill the loop -
            // finalize()'s own event::running/completed publish already handles
            // the terminal transition; this is purely a liveness pulse.
            //
            // This doesn't wait for the observers: a peer that crashed after
            // it received a pulse doesn't reply until it is fenced. The other
            // peers would get no pulses until then, and could fence this
            // locality although it is alive.
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::supervision::get_supervision_manager().publish_heartbeat(
                hpx::find_here(), hpx::supervision::event::running, epoch, ec);
            return true;
        };

        publish_pulse();

        while (!needs_stopping(ds.stop_heartbeat_, std::memory_order_acquire))
        {
            // Do not spin: pace consecutive publish_event calls.
            pace_consecutive_sweeps(
                ds.stop_heartbeat_, current_heartbeat_interval());

            if (needs_stopping(ds.stop_heartbeat_))
            {
                break;
            }

            // No check together with the first pulse above: init() has just
            // registered the name.
            if (publish_pulse())
            {
                check_registry_name();
            }
        }
    }
}    // namespace

namespace hpx::supervision::detail {

    // Free function (needs external linkage for the plain action wrapping it
    // below) returning this locality's current dispatch-cycle epoch.
    // dispatch_state is a private, file-local singleton with no component
    // instance of its own to attach an action to, so this mirrors the
    // hpx::detail::get_locality_name()/hpx_get_locality_name_action pattern HPX
    // itself uses for other per-locality state queries that have no natural
    // component to hang off of.
    std::uint64_t current_epoch_impl()
    {
        return get_dispatch_state().epoch_.load(std::memory_order_acquire);
    }
}    // namespace hpx::supervision::detail

HPX_PLAIN_ACTION(hpx::supervision::detail::current_epoch_impl,
    supervision_dispatch_current_epoch_action)

namespace {

    // Joins a peer that announced itself (see announce_to_peers()), if this
    // locality was asked to (see init_params::auto_join). A peer announcing
    // itself while this locality is still initializing is remembered and
    // joined once init() succeeded. Joins never wait here; the ones that
    // are still in flight when finalize() starts are retracted once they
    // complete, so that finalize() never waits for a peer that may be dead.
    //
    // Every join is bound to the init/finalize cycle it was accepted in (see
    // dispatch_state::cycle_). Given a cycle, as for the announcements that
    // arrived while that cycle was initializing, the peer is joined only if
    // that cycle is still the current one: if it ended, and a new cycle
    // started, the new cycle is not asked to join a peer announced to the
    // old one.
    //
    // An announcement names the registry of this locality the peer joined
    // (announced_to). One that was still on its way while that registry's
    // cycle ended is dropped as well: the peer never joined the registry of
    // the current cycle, so this cycle doesn't owe it a join in turn.
    void auto_join(hpx::id_type const& peer,
        hpx::naming::gid_type const& announced_to,
        std::optional<std::uint64_t> const announced_in_cycle = std::nullopt)
    {
        dispatch_state& ds = get_dispatch_state();

        hpx::supervision::registry local_registry;
        std::uint64_t cycle = 0;
        {
            std::scoped_lock<hpx::spinlock> l(ds.mtx_);
            if (!ds.auto_join_ ||
                (announced_in_cycle && *announced_in_cycle != ds.cycle_))
            {
                return;
            }

            auto const state = ds.state_.load(std::memory_order_acquire);
            if (state == dispatcher_lifecycle_state::initializing)
            {
                // registry_ isn't installed yet: the registry is checked
                // once it is, see init()
                ds.announced_while_initializing_.emplace_back(
                    peer, announced_to);
                return;
            }
            if (state != dispatcher_lifecycle_state::active)
            {
                return;    // finalize() started
            }
            if (!ds.registry_ ||
                ds.registry_.get_id().get_gid() != announced_to)
            {
                return;    // announced to the registry of an earlier cycle
            }
            local_registry = ds.registry_;
            cycle = ds.cycle_;
        }

        // Issued without holding the lock: sending the request may suspend
        // this thread. Joining a peer that is joined already just returns
        // its existing entry (see registry::join()).
        auto join = local_registry.join(peer);
        {
            // Recorded only if the cycle that issued the join is still the
            // current one: the flag alone may have been set again by a new
            // cycle that started while this thread was suspended above, whose
            // finalize() would then withdraw the join from its own registry,
            // not from the one that issued it.
            std::scoped_lock<hpx::spinlock> l(ds.mtx_);
            if (ds.auto_join_ && ds.cycle_ == cycle)
            {
                // Move the joins that completed to joins_, for finalize() to
                // leave them, and drop the ones that failed: they joined
                // nothing. (get() doesn't suspend, the futures are ready.)
                auto keep = ds.auto_joins_.begin();
                for (auto it = ds.auto_joins_.begin();
                    it != ds.auto_joins_.end(); ++it)
                {
                    if (!it->second.is_ready())
                    {
                        if (keep != it)
                        {
                            *keep = HPX_MOVE(*it);
                        }
                        ++keep;
                    }
                    else if (it->second.has_value())
                    {
                        ds.joins_.push_back(it->second.get());
                    }
                }
                ds.auto_joins_.erase(keep, ds.auto_joins_.end());

                ds.auto_joins_.emplace_back(peer, HPX_MOVE(join));
                return;
            }
        }

        // finalize() started meanwhile, it doesn't know about this join:
        // withdraw it from the registry that issued it
        local_registry.leave(peer, HPX_MOVE(join));
    }
}    // namespace

namespace hpx::supervision::detail {

    // Free function (needs external linkage for the plain action wrapping it
    // below), run on a locality a peer announced itself to, see
    // announce_to_peers(). registry is the registry of this locality the peer
    // joined, as a plain gid: the announcement doesn't keep it alive.
    void peer_ready_impl(
        hpx::id_type const& peer, hpx::naming::gid_type const& registry)
    {
        auto_join(peer, registry);
    }
}    // namespace hpx::supervision::detail

HPX_PLAIN_ACTION(hpx::supervision::detail::peer_ready_impl,
    supervision_dispatch_peer_ready_action)

namespace {

    // Called once init() succeeded: tells every peer the discovery pass
    // joined that this locality's registry is registered and its supervision
    // runtime is active, so that a peer asked to (see
    // init_params::auto_join) joins this locality in turn.
    //
    // HPX offers no notification for a locality that connects to the
    // application later, and the alternative, a peer polling the list of
    // localities and looking up the registry name of every new one, would
    // send requests to a locality that may still be starting up. The peers
    // announced to here are known to be up: their registries were just
    // joined. Fire-and-forget: a peer that went away meanwhile just misses
    // the announcement.
    void announce_to_peers(
        std::vector<hpx::supervision::discovered_peer> const& peers)
    {
        hpx::id_type const here = hpx::find_here();
        for (hpx::supervision::discovered_peer const& peer : peers)
        {
            // The peer joins in turn only if the registry this locality
            // joined is still the one of its current cycle, see auto_join().
            if (!peer.registry_client)
            {
                continue;
            }
            hpx::naming::gid_type const registry =
                hpx::naming::detail::get_stripped_gid(
                    peer.registry_client.get_id().get_gid());

            hpx::detail::try_catch_exception_ptr(
                [&]() {
                    hpx::post<supervision_dispatch_peer_ready_action>(
                        peer.locality, here, registry);
                },
                [](std::exception_ptr const&) {
                    // best effort only, see above
                });
        }
    }
}    // namespace

namespace hpx::supervision {

    hpx::future<std::uint64_t> current_epoch(hpx::id_type const& locality)
    {
        return hpx::async<supervision_dispatch_current_epoch_action>(locality);
    }

    std::uint64_t current_epoch(hpx::launch::sync_policy,
        hpx::id_type const& locality, hpx::error_code& ec)
    {
        return current_epoch(locality).get(ec);
    }

    namespace testing {

        void announce_for_testing(hpx::id_type const& to,
            hpx::id_type const& peer, hpx::naming::gid_type const& registry)
        {
            hpx::post<supervision_dispatch_peer_ready_action>(
                to, peer, hpx::naming::detail::get_stripped_gid(registry));
        }

        std::vector<server::peer_snapshot> local_snapshot_peers()
        {
            dispatch_state const& ds = get_dispatch_state();

            // Same guard failure_detection_loop() itself uses before touching
            // registry_ - returns empty if not currently active.
            if (needs_stopping(ds.stop_failure_detection_))
                return {};

            hpx::supervision::registry local_registry;
            {
                std::scoped_lock<hpx::spinlock> l(
                    const_cast<dispatch_state&>(ds).mtx_);
                local_registry = ds.registry_;
            }
            if (!local_registry)
                return {};
            return local_registry.snapshot_peers(hpx::launch::sync);
        }

        void set_failure_detection_poll_timeout_for_testing(
            hpx::chrono::steady_duration const& timeout)
        {
            hpx::supervision::set_failure_detection_timeout(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    timeout.value()));
        }

        void suspend_heartbeat_for_testing()
        {
            dispatch_state& ds = get_dispatch_state();

            ds.stop_heartbeat_.store(true, std::memory_order_release);

            hpx::future<void> local_heartbeat_task;
            {
                std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                local_heartbeat_task = HPX_MOVE(ds.heartbeat_task_);
            }
            if (local_heartbeat_task.valid())
            {
                local_heartbeat_task.get();
            }
        }

        void set_finalize_hook_for_testing(hpx::function<void()> hook)
        {
            std::scoped_lock<hpx::spinlock> l(finalize_hook_mtx);
            finalize_hook = HPX_MOVE(hook);
        }

        void set_silence_probe_hook_for_testing(
            hpx::function<void(hpx::id_type const&)> hook)
        {
            std::scoped_lock<hpx::spinlock> l(silence_probe_hook_mtx);
            silence_probe_hook = HPX_MOVE(hook);
        }

        void set_init_hook_for_testing(hpx::function<void()> hook)
        {
            std::scoped_lock<hpx::spinlock> l(init_hook_mtx);
            init_hook = HPX_MOVE(hook);
        }

        bool failure_detection_sweep_in_flight_for_testing()
        {
            if (!hpx::supervision::is_initialized())
                return false;
            return get_dispatch_state().sweep_in_flight_.load(
                std::memory_order_acquire);
        }

        void stop_background_loops()
        {
            // Stop and join both tasks the same way finalize() does, but stop
            // here: no event::completed publish, no name unregistration, no
            // state_ reset - the locality's last published event is left
            // stale on purpose.
            join_background_loops(get_dispatch_state());
        }
    }    // namespace testing

    ////////////////////////////////////////////////////////////////////////////
    hpx::shared_future<registry> init(
        hpx::chrono::steady_duration const& discovery_timeout)
    {
        // all remote localities, no automatic joins: what init() always did
        return init(init_params{.discovery_timeout = discovery_timeout});
    }

    hpx::shared_future<registry> init(init_params const& params)
    {
        dispatch_state& ds = get_dispatch_state();

        auto expected = dispatcher_lifecycle_state::uninitialized;
        if (ds.state_.compare_exchange_strong(
                expected, dispatcher_lifecycle_state::initializing))
        {
            // Peers announcing themselves from now on are joined, if asked
            // to (see init_params::auto_join).
            std::uint64_t this_cycle = 0;
            {
                std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                ds.auto_join_ = params.auto_join;
                ds.announced_while_initializing_.clear();
                this_cycle = ++ds.cycle_;    // a new cycle starts
            }

            // Winner: publish in_flight_init_ before running the sequence so
            // losers observing "initializing" have something to attach to.
            hpx::future<std::vector<discovered_peer>> f =
                hpx::async(&run_init_sequence, params);

            hpx::shared_future<registry> sf = f.then(hpx::launch::sync,
                [&ds](hpx::future<std::vector<discovered_peer>>&& result)
                    -> registry {
                    if (result.has_value())
                    {
                        std::vector<discovered_peer> const joined =
                            result.get();
                        std::vector<
                            std::pair<hpx::id_type, hpx::naming::gid_type>>
                            announced;
                        std::uint64_t cycle = 0;
                        registry local_registry;

                        // what an earlier cycle left, before the
                        // dispatcher is active again (see clear_hints)
                        clear_hints();
                        {
                            std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                            ds.in_flight_init_ = hpx::shared_future<registry>();

                            ds.state_.store(dispatcher_lifecycle_state::active);

                            // Reset the stop flags in case a prior
                            // init/finalize cycle left it set (dispatch_api
                            // can presumably be re-initialized after
                            // finalize()).
                            ds.stop_failure_detection_.store(
                                false, std::memory_order_release);
                            ds.stop_heartbeat_.store(
                                false, std::memory_order_release);

                            // Start the poll loops as the last step of the
                            // success path., after discover_and_join() has
                            // returned, so the loops never race
                            // initialization.
                            ds.failure_detection_task_ =
                                hpx::async(&failure_detection_loop);

                            ds.heartbeat_task_ = hpx::async(&heartbeat_loop);

                            // Join the peers that announced themselves while
                            // this locality was initializing, see auto_join().
                            announced.swap(ds.announced_while_initializing_);
                            cycle = ds.cycle_;
                            local_registry = ds.registry_;

                            // The joins of the discovery pass, left again by
                            // finalize().
                            ds.joins_.clear();
                            ds.joins_.reserve(joined.size());
                            for (discovered_peer const& peer : joined)
                            {
                                ds.joins_.push_back(peer.joined());
                            }
                        }

                        // Neither of these waits for anything, but sending
                        // may suspend, so the lock is not held. The joins
                        // are bound to this cycle: if it ends meanwhile, and
                        // a new one starts, they are dropped (see
                        // auto_join()).
                        for (auto const& [peer, announced_to] : announced)
                        {
                            auto_join(peer, announced_to, cycle);
                        }
                        announce_to_peers(joined);
                        return local_registry;
                    }

                    std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                    ds.registry_ = hpx::supervision::registry();
                    ds.auto_join_ = false;
                    ds.announced_while_initializing_.clear();

                    ds.in_flight_init_ = shared_future<registry>();
                    ds.state_.store(dispatcher_lifecycle_state::uninitialized);

                    result.get();    // rethrow exception, if any
                    return {};
                });

            // Published for the init() calls arriving while this cycle
            // initializes, but only if it still does: the continuation above
            // runs inline if the sequence completed already, and may suspend
            // (sending the announcements) after it made the cycle active. A
            // finalize() may then have ended this cycle, and a new init() may
            // have started the next one meanwhile, whose callers must not
            // attach to this cycle's registry.
            {
                std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                // acquire: finalize() changes state_ without holding mtx_
                if (ds.cycle_ == this_cycle &&
                    ds.state_.load(std::memory_order_acquire) ==
                        dispatcher_lifecycle_state::initializing)
                {
                    ds.in_flight_init_ = sf;
                }
            }

            return sf;
        }

        switch (expected)
        {
        case dispatcher_lifecycle_state::active:
            return make_active_handle(ds);

        case dispatcher_lifecycle_state::finalizing:
            return hpx::make_exceptional_future<registry>(HPX_GET_EXCEPTION(
                hpx::error::invalid_status, "hpx::supervision::init",
                "cannot initialize while a concurrent finalize() is in "
                "progress"));

        case dispatcher_lifecycle_state::initializing:
        default:
            // The picked 30s timeout is long enough that a normal CAS-publish
            // handoff will never legitimately hit it, but also short enough
            // that a genuinely stuck/deadlocked winner still eventually
            // surfaces an error instead of hanging forever
            auto const timeout =
                hpx::chrono::steady_duration(std::chrono::seconds(30))
                    .from_now();

            // Attach to the in-flight init. NOTE: narrow, documented spin
            // window between the winner's CAS and its in_flight_init_ publish.
            while (std::chrono::steady_clock::now() < timeout)
            {
                {
                    std::scoped_lock<hpx::spinlock> l(ds.mtx_);
                    if (ds.in_flight_init_.valid())
                    {
                        return ds.in_flight_init_;
                    }
                }

                auto const current = ds.state_.load(std::memory_order_acquire);
                if (current == dispatcher_lifecycle_state::active)
                {
                    return make_active_handle(ds);
                }
                if (current != dispatcher_lifecycle_state::initializing)
                {
                    break;
                }
                hpx::this_thread::yield();
            }

            return hpx::make_exceptional_future<registry>(
                HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    hpx::throwmode::lightweight, "hpx::supervision::init",
                    "timed out attaching to a concurrent init() call; retry"));
        }
    }
    ////////////////////////////////////////////////////////////////////////////
    registry init(hpx::launch::sync_policy,
        hpx::chrono::steady_duration const& discovery_timeout)
    {
        return init(discovery_timeout).get();
    }

    registry init(hpx::launch::sync_policy, init_params const& params)
    {
        return init(params).get();
    }

    void finalize()
    {
        dispatch_state& ds = get_dispatch_state();

        // Leave the active state under the lock that also decides whether
        // the handler for a failure of the root locality starts, so that
        // either that handler has started already (and owns the process), or
        // it won't start anymore (see
        // hpx::supervision::detail::begin_finalize()).
        if (!hpx::supervision::detail::begin_finalize([&ds]() {
                // Acquire/release, as the other transitions of state_: the
                // winner sees the state the init() cycle published, and
                // is_initialized() (an acquire load) sees this one. The order
                // against starting the handler comes from the lock.
                auto expected = dispatcher_lifecycle_state::active;
                return ds.state_.compare_exchange_strong(expected,
                    dispatcher_lifecycle_state::finalizing,
                    std::memory_order_acq_rel, std::memory_order_acquire);
            }))
        {
            // Documented no-op: uninitialized, still initializing, or already
            // finalizing all resolve immediately with zero side effects - no
            // event published, no name touched, no component destroyed.
            return;
        }

        // This locality is leaving: refuse new observers right away, so that
        // no other locality starts waiting for it, and it starts no new
        // deliveries (which would wait for the new observer), while it leaves.
        // The registries of this locality refuse new joins for the same
        // reason, until the next init() (see detail::refuses_joins()).
        // Observers registered before still get the completed event below.
        ds.refusing_joins_.store(true, std::memory_order_relaxed);
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::supervision::get_supervision_manager().refuse_new_observers(
                true, ec);
        }

        // testing support
        run_finalize_hook();

        // Signal the loops to stop as early as possible, before any teardown of
        // the state the loops still reference, and join them before releasing
        // registry_ ownership - the loop dereferences registry_'s shadows, so
        // this must complete first to avoid a dangling reference during
        // extraction/publish. A failure inside the loop must not abort
        // finalization (wait() doesn't rethrow).
        join_background_loops(ds);

        // Winner: extract the owned registry under the lock so no other thread
        // can observe a half-torn-down registry_.
        hpx::supervision::registry local_registry;
        std::vector<
            std::pair<hpx::id_type, hpx::future<hpx::supervision::joined_peer>>>
            auto_joins;
        std::vector<hpx::supervision::joined_peer> joins;

        {
            std::scoped_lock<hpx::spinlock> l(ds.mtx_);
            local_registry = HPX_MOVE(ds.registry_);

            // Drop any settled handle from the completed init cycle so a later
            // cycle's attaching caller can never observe it.
            ds.in_flight_init_ =
                hpx::shared_future<hpx::supervision::registry>();

            // No more automatic joins, see auto_join().
            ds.auto_join_ = false;
            auto_joins.swap(ds.auto_joins_);
            joins.swap(ds.joins_);
        }

        HPX_ASSERT(local_registry);    // active implies registry_ was set

        // Retract the automatic joins still in flight once they complete,
        // rather than waiting for them (the peer may be dead). The ones that
        // completed are left below, with the other joins of this cycle; the
        // ones that failed joined nothing.
        for (auto& [peer, join] : auto_joins)
        {
            if (!join.is_ready())
            {
                local_registry.leave(peer, HPX_MOVE(join));
            }
            else if (join.has_value())
            {
                joins.push_back(join.get());
            }
        }

        // Leave the peers this cycle joined: the discovery pass and the
        // automatic joins. Each leave releases only the reference its join
        // holds, so a peer someone else joined as well stays joined (see
        // registry::leave()).
        //
        // The leaves are waited for: a leave removes the peer's local
        // supervision state, which all registries on this locality share. One
        // that came after finalize() returned could remove the state of a
        // join of the same peer by the next init() cycle. The wait doesn't
        // depend on the peers: a leave does its part on this locality first,
        // and doesn't wait for the peer's replies (see
        // server::registry::cleanup_peer()).
        std::vector<hpx::future<void>> leaves;
        leaves.reserve(joins.size());
        for (hpx::supervision::joined_peer const& joined : joins)
        {
            leaves.push_back(local_registry.leave(joined.target, joined));
        }
        hpx::wait_all(leaves);

        // Tell the observers of this locality that it leaves normally: its
        // peers latch event::completed in the state they mirror for it, stop
        // probing it, and pass it on to their own observers (see
        // server::registry::register_observers()).
        //
        // First make sure the current state has advanced to running as otherwise
        // the publication of completed below will fail. This is done as well if
        // the heartbeat has published running already: heartbeats skip
        // localities that are still busy with an earlier event. An observer
        // that has seen only started would refuse completed.
        //
        // Both events are recorded right here, before finalize() goes on
        // (with publish_event_tracked(), which the asynchronous
        // publish_event() uses as well): a later init() on this locality
        // starts from the state they leave. The observers are notified in
        // the background, in this order, and finalize() waits for them at
        // most one heartbeat interval: an observer that doesn't answer (its
        // locality may have died without its connection reporting an error)
        // must not hold up the leave. That is about as long as a live
        // observer needs for an event, it gets one every interval. What isn't
        // delivered by then goes on in the background.
        //
        // The observers on one locality are notified one after the other (see
        // supervision_manager::fire_events()), so an observer that doesn't
        // answer still delays the others on its locality, in the background.
        // The observers on other localities get the events right away.
        auto const epoch = ds.epoch_.load(std::memory_order_acquire);

        std::exception_ptr publish_failure;
        hpx::detail::try_catch_exception_ptr(
            [&]() {
                hpx::id_type const here = hpx::find_here();
                auto const& manager =
                    hpx::supervision::get_supervision_manager();

                if (auto const state = hpx::supervision::query_state(here);
                    state.last_event == hpx::supervision::event::started ||
                    state.last_event == hpx::supervision::event::running)
                {
                    static_cast<void>(manager.publish_event_tracked(
                        here, hpx::supervision::event::running, epoch));
                }

                // Delivered to each observer after running, so this one is
                // the last to wait for.
                auto const completed = manager.publish_event_tracked(
                    here, hpx::supervision::event::completed, epoch);
                if (completed.delivered.valid() &&
                    completed.delivered.wait_for(
                        current_heartbeat_interval()) !=
                        hpx::future_status::ready)
                {
                    LRT_(info).format(
                        "supervision finalize: the observers of locality {} "
                        "were not all told within one heartbeat interval "
                        "that it leaves, the delivery goes on in the "
                        "background",
                        hpx::get_locality_id());
                }
            },
            [&](std::exception_ptr const& e) {
                // Best-effort: still unregister/re-arm below even if event
                // publication failed, so a transient failure never permanently
                // strands the lifecycle at `finalizing`.
                publish_failure = e;
            });

        // Unregister registry name before releasing ownership, so no new peer
        // can discover either component mid-teardown.
        hpx::error_code ec2(hpx::throwmode::lightweight);
        local_registry.unregister_name(hpx::launch::sync, ec2);

        // Let the client go out of scope here: client_'s default
        // manage_lifetime=true means each destructor releases this locality's
        // ownership of the underlying component.
        local_registry = hpx::supervision::registry();

        // Re-arm: a subsequent init() call can now start a fresh registry pair
        // from scratch.
        ds.state_.store(dispatcher_lifecycle_state::uninitialized,
            std::memory_order_release);

        if (publish_failure)
        {
            std::rethrow_exception(publish_failure);
        }
    }

    bool detail::refuses_joins() noexcept
    {
        dispatch_state const& ds = get_dispatch_state();
        return ds.refusing_joins_.load(std::memory_order_relaxed);
    }

    bool is_initialized() noexcept
    {
        dispatch_state const& ds = get_dispatch_state();
        return ds.state_.load(std::memory_order_acquire) ==
            dispatcher_lifecycle_state::active;
    }

    ////////////////////////////////////////////////////////////////////////////
    hpx::future<lifecycle_state> query_state(registry const& handle)
    {
        if (!handle)
        {
            return hpx::make_exceptional_future<lifecycle_state>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::supervision::query_state",
                    "the given registry is not valid"));
        }
        auto const here = hpx::find_here();
        return hpx::supervision::query_state(here, here);
    }

    lifecycle_state query_state(
        hpx::launch::sync_policy, registry const& handle, hpx::error_code& ec)
    {
        return query_state(handle).get(ec);
    }

    hpx::future<lifecycle_state> query_state(
        registry const&, discovered_peer const& peer)
    {
        if (!peer.locality)
        {
            return hpx::make_exceptional_future<lifecycle_state>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::supervision::query_state",
                    "the given peer does not hold a valid locality"));
        }

        // peer.locality is passed as both the locality to contact and the
        // target to query: a locality's own lifecycle events are always
        // published under its own id (see run_init_sequence()'s
        // publish_event(here, ...) and the query_state(registry const&)
        // overload above, which does the same with hpx::find_here() for both
        // arguments). There is no separate sentinel/target identity to
        // resolve here - this simply performs that same self-query remotely,
        // against peer.locality's own supervision manager.
        return hpx::supervision::query_state(peer.locality, peer.locality);
    }

    lifecycle_state query_state(hpx::launch::sync_policy,
        registry const& handle, discovered_peer const& peer,
        hpx::error_code& ec)
    {
        return query_state(handle, peer).get(ec);
    }

    hpx::future<publish_result> publish_event(
        registry const& handle, event const ev, std::uint64_t const epoch)
    {
        if (!handle)
        {
            return hpx::make_exceptional_future<publish_result>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::supervision::publish_event",
                    "the given registry is not valid"));
        }

        auto const here = hpx::find_here();
        return hpx::supervision::publish_event(here, here, ev, epoch);
    }

    publish_result publish_event(hpx::launch::sync_policy,
        registry const& handle, event const ev, std::uint64_t const epoch,
        hpx::error_code& ec)
    {
        if (!handle)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::publish_event",
                "the given registry is not valid");
            return publish_result::already_terminal;
        }

        // the synchronous overload, which waits for the observers (the
        // asynchronous one returns once the event is recorded)
        auto const here = hpx::find_here();
        return hpx::supervision::publish_event(
            hpx::launch::sync, here, here, ev, epoch, ec);
    }
}    // namespace hpx::supervision
