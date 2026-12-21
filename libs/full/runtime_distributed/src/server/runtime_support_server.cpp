//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/string_util.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threadmanager.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/runtime_distributed.hpp>
#include <hpx/runtime_distributed/detail/dijkstra_termination_token.hpp>
#include <hpx/runtime_distributed/find_localities.hpp>
#include <hpx/runtime_distributed/runtime_fwd.hpp>
#include <hpx/runtime_distributed/server/runtime_support.hpp>
#include <hpx/runtime_distributed/stubs/runtime_support.hpp>

#ifdef HPX_HAVE_LIB_MPI_BASE
#include <hpx/modules/mpi_base.hpp>
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <iostream>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
// Serialization support for the runtime_support actions
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::load_components_action,
    load_components_action, hpx::actions::load_components_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::call_startup_functions_action,
    call_startup_functions_action,
    hpx::actions::call_startup_functions_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::call_shutdown_functions_action,
    call_shutdown_functions_action,
    hpx::actions::call_shutdown_functions_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::shutdown_action, shutdown_action,
    hpx::actions::shutdown_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::shutdown_all_action,
    shutdown_all_action, hpx::actions::shutdown_all_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::terminate_action,
    terminate_action, hpx::actions::terminate_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::terminate_all_action,
    terminate_all_action, hpx::actions::terminate_all_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::get_config_action,
    get_config_action, hpx::actions::get_config_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::garbage_collect_action,
    garbage_collect_action, hpx::actions::garbage_collect_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::create_performance_counter_action,
    create_performance_counter_action,
    hpx::actions::create_performance_counter_action_id)
HPX_REGISTER_ACTION_ID(hpx::components::server::runtime_support::
                           remove_from_connection_cache_action,
    remove_from_connection_cache_action,
    hpx::actions::remove_from_connection_cache_action_id)
#if defined(HPX_HAVE_NETWORKING)
HPX_REGISTER_ACTION_ID(
    hpx::components::server::runtime_support::dijkstra_termination_action,
    dijkstra_termination_action, hpx::actions::dijkstra_termination_action_id)
#endif

///////////////////////////////////////////////////////////////////////////////
HPX_DEFINE_COMPONENT_NAME(
    hpx::components::server::runtime_support, hpx_runtime_support)
HPX_DEFINE_GET_COMPONENT_TYPE_STATIC(hpx::components::server::runtime_support,
    to_int(hpx::components::component_enum_type::runtime_support))

namespace hpx {

    // helper function to stop evaluating counters during shutdown
    void stop_evaluating_counters(bool terminate = false);
}    // namespace hpx

///////////////////////////////////////////////////////////////////////////////
namespace hpx::components::server {

    ///////////////////////////////////////////////////////////////////////////
    runtime_support::runtime_support(hpx::util::runtime_configuration& cfg)
      : stop_called_(false)
      , stop_done_(false)
      , terminated_(false)
      , force_disconnected_(false)
      , main_thread_id_(std::this_thread::get_id())
      , shutdown_all_invoked_(false)
#if defined(HPX_HAVE_NETWORKING)
      , dijkstra_color_(false)
#endif
      , modules_(cfg.modules())
      , shutdown_sequence_(shutdown_sequence_state::none)
    {
    }

    static void notify_supervision_of_shutdown(bool removed = false) noexcept;

    // How long the locality that removes another one with
    // hpx::force_disconnect() waits for the removed locality to run its
    // (pre-)shutdown functions and to stop, see remove_locality(). The
    // removed locality knows that it is removed from then on, see
    // shutdown().
    // Not used in builds without networking.
    [[maybe_unused]] constexpr std::chrono::seconds
        force_disconnect_notify_timeout(5);

    // function to be called during shutdown
    // Action: shut down this runtime system instance
    void runtime_support::shutdown(double const timeout,
        hpx::id_type const& respond_to, bool const force_disconnect)
    {
        // A locality that another one removes with hpx::force_disconnect()
        // stops without hpx::disconnect() or hpx::finalize() having run on
        // it, so nothing has run its (pre-)shutdown functions: run them here,
        // in the same order hpx::disconnect() does. Whatever a library or an
        // application registered to be done when the runtime ends (e.g. the
        // supervision dispatcher resetting its process-wide state, so that a
        // later runtime in the same process can initialize it again) would
        // be skipped otherwise. A locality that is shutting down already
        // has run them (or runs them), see call_shutdown_functions(), which
        // advances the runtime's state. The state check alone can't keep
        // them from running twice: the locality may start hpx::disconnect()
        // right now, which passes its own check of the state as well.
        // call_shutdown_functions() lets only one of the two run each list
        // and makes the other wait for it to finish. For the same reason
        // this calls it as well if another path has started running the
        // lists already (the state is past 'running' then): it waits for
        // them to finish, so that this doesn't stop the locality underneath
        // callbacks still running. A runtime that is past 'running' without
        // running the lists (e.g. hpx::stop()) doesn't run them here either.
        // The state is read first: call_shutdown_functions() advances it only
        // after claiming the lists, and reading the state (sequentially
        // consistent) synchronizes with that store, so the claim is visible
        // to the load of shutdown_sequence_ that follows.
        //
        // Supervision is told first, as when the termination detection of
        // hpx::finalize() reaches this locality: a shutdown function may wait
        // for its services to end, which they do only once told.
        //
        // Once the lists have run, a concurrent hpx::disconnect() may reach
        // stop() before this does. The locality has been removed by then,
        // which stop() has to know: see force_disconnected_.
        if (force_disconnect)
        {
            std::lock_guard<std::mutex> l(mtx_);
            force_disconnected_ = true;
        }

        if (force_disconnect &&
            (get_runtime().get_state() < hpx::state::pre_shutdown ||
                shutdown_sequence_.load(std::memory_order_acquire) !=
                    shutdown_sequence_state::none))
        {
            // The remover waits for this locality to run the functions and
            // to stop for force_disconnect_notify_timeout only (see
            // remove_locality()), then removes it from the other localities'
            // connection caches and from AGAS. From then on, no reply reaches
            // this locality anymore: a function still waiting for one (e.g.
            // the result of an action it called on the console) would wait
            // forever, and this locality would never stop. So once that time
            // has passed, all calls still waiting for a reply are completed
            // with hpx::error::locality_was_disconnected, as for a locality
            // that left all others (see stop()). The timer ends as soon as
            // the functions have run, so it doesn't keep stop() from ending.
            hpx::promise<void> functions_done;
            hpx::future<void> timer;
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            timer = hpx::async([done = functions_done.get_future()]() {
                if (done.wait_for(force_disconnect_notify_timeout) ==
                    hpx::future_status::timeout)
                {
                    parcelset::detail::abandon_all_outstanding_calls();
                }
            });
#endif
            auto end_timer = hpx::experimental::scope_exit([&]() noexcept {
                functions_done.set_value();
                if (timer.valid())
                {
                    timer.wait();
                }
            });

            notify_supervision_of_shutdown(true);
            call_shutdown_functions(true);
            call_shutdown_functions(false);
        }

        // A locality that is removed tells the remover as soon as its
        // (pre-)shutdown functions have run, see remove_locality(): the
        // remover doesn't need to wait for the threads to end in stop().
        if (force_disconnect && respond_to)
        {
            hpx::trigger_lco_event(respond_to, false);
            stop(timeout, hpx::invalid_id, false, force_disconnect);
            return;
        }

        // initiate system shutdown
        stop(timeout, respond_to, false, force_disconnect);
    }

    // function to be called to terminate this locality immediately
    void runtime_support::terminate(
        [[maybe_unused]] hpx::id_type const& respond_to)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        // push pending logs
        components::cleanup_logging();

        if (respond_to)
        {
            // respond synchronously
            using void_lco_type = lcos::base_lco_with_value<void>;
            using action_type = void_lco_type::set_event_action;

            naming::address addr;
            if (agas::is_local_address_cached(respond_to, addr))
            {
                // execute locally, action is executed immediately as it is
                // a direct_action
                hpx::detail::post_l<action_type>(respond_to, HPX_MOVE(addr));
            }
#if defined(HPX_HAVE_NETWORKING)
            else
            {
                // apply remotely, parcel is sent synchronously
                hpx::detail::post_r_sync<action_type>(
                    HPX_MOVE(addr), respond_to);
            }
#endif
        }
#else
        HPX_ASSERT(false);
#endif
        std::abort();
    }
}    // namespace hpx::components::server

///////////////////////////////////////////////////////////////////////////////
namespace {

    // wait for all futures to become ready, ignore disconnected locality errors
    void wait_all_ignore_disconnected_localities(
        std::vector<hpx::future<void>>& results)
    {
        if (!hpx::wait_all_nothrow(results))
        {
            return;
        }

        // re throw possible errors
        for (auto& result : results)
        {
            if (!result.has_exception())
            {
                continue;
            }

            hpx::detail::try_catch_exception_ptr<hpx::exception>(
                [&]() { result.get(); },
                [&](hpx::exception const& e) {
                    if (!hpx::parcelset::is_locality_lost_error(e))
                    {
                        throw e;
                    }
                },
                [&](std::exception_ptr const& ep) {
                    std::rethrow_exception(ep);
                });
        }
    }

    // How long a locality that is removed (or removes itself) waits for the
    // other localities to be told to drop their cached connections to it, see
    // remove_locality_from_connection_cache. The same time remove_locality
    // waits for the locality it removes to be told to shut down.
    constexpr std::chrono::seconds connection_cache_removal_timeout(5);

    // Like wait_all_ignore_disconnected_localities above, but waits for a
    // limited time only. Used where each future is the answer of another
    // locality, and that locality may be unreachable without being known as
    // gone: it may have died without having been disconnected, or the network
    // to it may be partitioned. Waiting for its answer would block the caller
    // for as long as that lasts, which may be forever. A future that is not
    // ready once the time is up is ignored, just like one that reports a
    // disconnected locality. Errors of the futures that did become ready are
    // handled as above. Returns the number of futures that were ignored
    // because they did not become ready in time.
    std::size_t wait_all_ignore_disconnected_localities(
        std::vector<hpx::future<void>>& results,
        std::chrono::steady_clock::duration const timeout)
    {
        auto const deadline = std::chrono::steady_clock::now() + timeout;

        std::vector<hpx::future<void>> answered;
        answered.reserve(results.size());
        for (hpx::future<void>& f : results)
        {
            if (f.wait_until(deadline) == hpx::future_status::ready)
            {
                answered.push_back(HPX_MOVE(f));
            }
        }

        // Futures that were not answered are simply dropped: whatever
        // completes them later finds them abandoned, which is fine.
        std::size_t const unanswered = results.size() - answered.size();
        results.clear();

        wait_all_ignore_disconnected_localities(answered);
        return unanswered;
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
namespace hpx::components::server {

    // Tell this locality's supervision manager that the locality is shutting
    // down. Supervision services that run until they are told to stop (the
    // periodic loops of the supervision dispatcher) end on their own once
    // this has been called. They have to: termination detection and stop()
    // both wait until no HPX thread is left on a locality, and a locality's
    // application may well never finalize supervision itself (a connecting
    // worker, for instance, can't know when the application ends). Called
    // before the first termination detection runs, so before any
    // pre-shutdown function. 'removed' tells it that another locality has
    // removed this one (hpx::force_disconnect()), see
    // supervision_manager::was_removed().
    static void notify_supervision_of_shutdown(
        [[maybe_unused]] bool const removed) noexcept
    {
#if defined(HPX_HAVE_SUPERVISION)
        supervision::get_supervision_manager().start_shutdown(removed);
#endif
    }

    // initiate system shutdown for all localities
    static void invoke_shutdown_functions(
        [[maybe_unused]] std::vector<hpx::id_type> const& localities,
        [[maybe_unused]] bool pre_shutdown)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        std::vector<hpx::future<void>> results;
        results.reserve(localities.size());

        for (auto const& l : localities)
        {
            using call_shutdown_functions_action = hpx::components::server::
                runtime_support::call_shutdown_functions_action;
            results.push_back(
                hpx::async(call_shutdown_functions_action(), l, pre_shutdown));
        }

        wait_all_ignore_disconnected_localities(results);
#else
        HPX_ASSERT(false);
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_NETWORKING)
    void runtime_support::dijkstra_make_black()
    {
        // Rule 1: A machine sending a message makes itself black.
        if (!dijkstra_color_)
        {
            dijkstra_color_ = true;
        }
    }

    bool runtime_support::send_dijkstra_termination_token(
        [[maybe_unused]] std::uint32_t const target_locality_id,
        [[maybe_unused]] std::uint32_t initiating_locality_id,
        [[maybe_unused]] std::uint32_t num_localities,
        [[maybe_unused]] bool dijkstra_token)
    {
        // First wait for this locality to become passive. We do this by
        // periodically checking the number of still running threads.
        //
        // Rule 0: When active, machine nr.i + 1 keeps the token; when passive,
        // it hands over the token to machine nr.i.
        threads::threadmanager const& tm =
            hpx::applier::get_applier().get_thread_manager();

        // if the threading system is not finished running after a small amount
        // of time we assume that more work has to be done
        bool const passive = tm.wait_for(std::chrono::milliseconds(10));
        [[maybe_unused]] auto const result = tm.cleanup_terminated(true);

        // Now this locality has become passive, thus we can send the token
        // to the next locality.
        //
        // Rule 2: When machine nr.i + 1 propagates the probe, it hands over a
        // black token to machine nr.i if it is black itself, whereas while
        // being white it leaves the color of the token unchanged.
        // Rule 5: Upon transmission of the token to machine nr.i, machine
        // nr.i + 1 becomes white. Capture and clear the color in one step, so
        // that a concurrent dijkstra_make_black() cannot slip in between the
        // token decision and the whitening, and whiten before handing the
        // token to the parcelport. The token can complete its round trip
        // before the send completion callback is observed, delivering a black
        // token to the initiator or turning this locality black again through
        // a message sent in between, and whitening after that point erases
        // that taint. If the send fails the taint is restored so that a retry
        // carries it.
        bool const was_black = dijkstra_color_.exchange(false);
        if (!passive || was_black)
            dijkstra_token = true;

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        // Only the post_cb completion callback ever counts down the latch;
        // this function merely waits for it. latch and ec are stack
        // variables that stay alive until wait() returns, which only
        // happens after the callback has run.
        auto l = std::make_shared<hpx::latch>(1);
        std::error_code ec;

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                hpx::id_type const id(
                    naming::get_id_from_locality_id(target_locality_id));

                hpx::post_cb<dijkstra_termination_action>(
                    id,
                    [&, l](std::error_code const& e, parcelset::parcel const&) {
                        ec = e;
                        l->count_down(1);
                    },
                    initiating_locality_id, num_localities, dijkstra_token);

                // post_cb returned without throwing, i.e. the completion
                // callback above has been registered and is guaranteed to run
                // (and count down the latch) eventually.
                l->wait();
                if (ec)
                {
                    if (was_black)
                        dijkstra_color_ = true;
                    return false;
                }
                return true;
            },
            [&](std::exception_ptr const& e) {
                // post_cb threw synchronously, i.e. the completion callback
                // above was never registered and will never run. Force the
                // latch's counter to zero ourselves so its destructor's
                // invariant holds, then rethrow.
                l->count_down(1);
                if (was_black)
                    dijkstra_color_ = true;

                if (!hpx::parcelset::is_locality_lost_error(e))
                {
                    std::rethrow_exception(e);
                }
                return false;
            });
#else
        HPX_ASSERT(false);
        return false;
#endif
    }

    // invoked during termination detection
    void runtime_support::dijkstra_termination(
        std::uint32_t const initiating_locality_id,
        std::uint32_t const num_localities, bool const dijkstra_token)
    {
        applier::applier& appl = hpx::applier::get_applier();
        agas::addressing_service& agas_client = naming::get_agas_client();

        agas_client.start_shutdown();

        // The first token to arrive is how this locality learns that the
        // application is shutting down.
        notify_supervision_of_shutdown();

        parcelset::parcelhandler const& ph = appl.get_parcel_handler();
        ph.flush_parcels();

        std::uint32_t locality_id = get_locality_id();

        if (initiating_locality_id == locality_id)
        {
            // we received the token after a full circle
            if (dijkstra_token)
            {
                dijkstra_color_ = true;    // unsuccessful termination
            }

            // We need the lock here to ensure the mutual exclusion of
            // hpx::latch::count_down and hpx::latch::~latch
            std::unique_lock<dijkstra_mtx_type> const l(dijkstra_mtx_);
            [[maybe_unused]] hpx::util::ignore_while_checking<
                std::unique_lock<dijkstra_mtx_type>> il(&l);
            dijkstra_cond_->count_down(1);
            return;
        }

        if (0 == locality_id)
            locality_id = num_localities;

        // accommodate for disconnected localities
        bool const token_sent =
            detail::dijkstra_forward_token(locality_id, initiating_locality_id,
                [&](std::uint32_t const target_locality_id) {
                    return send_dijkstra_termination_token(target_locality_id,
                        initiating_locality_id, num_localities, dijkstra_token);
                });

        if (!token_sent && initiating_locality_id != agas::get_locality_id())
        {
            // The regular ring-forwarding failed (every locality between us and
            // the initiator is unreachable). Fall back to notifying the
            // initiator directly; retry a bounded number of times in case the
            // failure is transient, rather than giving up after a single
            // attempt.
            constexpr int max_fallback_attempts = 3;

            bool fallback_sent = false;
            for (int attempt = 0;
                !fallback_sent && attempt != max_fallback_attempts; ++attempt)
            {
                fallback_sent =
                    send_dijkstra_termination_token(initiating_locality_id,
                        initiating_locality_id, num_localities, dijkstra_token);
            }

            if (!fallback_sent)
            {
                // Nothing more can be done from this locality: the initiator is
                // unreachable from here. Report this loudly instead of silently
                // dropping the token, as the initiator will otherwise wait for
                // it indefinitely.
                LRT_(error).format(
                    "runtime_support::dijkstra_termination: failed to "
                    "deliver the termination token back to the initiating "
                    "locality {} after {} attempts; termination detection "
                    "on that locality may hang.",
                    initiating_locality_id, max_fallback_attempts);
            }
        }
    }
#endif

    // Kick off termination detection, this is modeled after Dijkstra's paper:
    // http://www.cs.mcgill.ca/~lli22/575/termination3.pdf.
    std::size_t runtime_support::dijkstra_termination_detection(
        [[maybe_unused]] std::vector<hpx::id_type> const& locality_ids)
    {
#if defined(HPX_HAVE_NETWORKING)
        std::uint32_t const num_localities =
            static_cast<std::uint32_t>(locality_ids.size());
        if (num_localities == 1)
#endif

        {
            // While no real distributed termination detection has to be
            // performed, we should still wait for the thread-queues to drain.
            applier::applier& appl = hpx::applier::get_applier();
            threads::threadmanager const& tm = appl.get_thread_manager();

            tm.wait();
            [[maybe_unused]] auto const result = tm.cleanup_terminated(true);

            return 0;
        }

#if defined(HPX_HAVE_NETWORKING)
        std::uint32_t const initiating_locality_id = get_locality_id();

        std::size_t count = 0;    // keep track of number of trials

        // A probe that could not be handed to any other locality will not be
        // delivered by repeating it, the ring is simply missing a locality.
        // Bound those retries the way dijkstra_termination already bounds its
        // own fallback, so an unreachable locality ends shutdown with a
        // diagnostic instead of probing until the job hits its wall clock. A
        // probe that is delivered and returns black is an ordinary
        // unsuccessful probe under rule 3 and stays unbounded.
        constexpr std::size_t max_undeliverable_probes = 3;
        std::size_t undeliverable_probes = 0;
        bool reprobe = false;

        {
            do
            {
                LRT_(info).format(
                    "runtime_support::dijkstra_termination_detection: "
                    "initiates a probe by making itself white and sending a "
                    "white token to next machine.");

                // Rule 4: Machine nr.0 initiates a probe by making itself white
                // and sending a white token to machine nr.N - 1.
                dijkstra_color_ = false;    // start off with white
                dijkstra_cond_ = std::make_unique<hpx::latch>(2);

                // Start each probe at the initiator's predecessor in the ring.
                // dijkstra_forward_token consumes target_id (it walks it
                // backwards in-place), so it has to be re-initialized for every
                // probe; reusing the value left over from the previous probe
                // makes a repeated probe walk past the other localities and the
                // initiator ends up handing the token to itself indefinitely.
                std::uint32_t target_id = initiating_locality_id;
                if (0 == target_id)
                    target_id = num_localities;

                {
                    // The ring walk ends at the initiator, so its last hop
                    // hands the token back to this locality, and the fallback
                    // below targets this locality as well. Both of those sends
                    // are local and therefore always succeed, so a probe that
                    // reached nobody still reports a successful handoff. Track
                    // whether some other locality accepted the token and count
                    // undeliverable probes off that instead.
                    bool reached_other_locality = false;

                    // accommodate for disconnected localities
                    bool token_sent = detail::dijkstra_forward_token(target_id,
                        initiating_locality_id,
                        [&](std::uint32_t const target_locality_id) {
                            bool const sent = send_dijkstra_termination_token(
                                target_locality_id, initiating_locality_id,
                                num_localities, dijkstra_color_);
                            if (sent &&
                                target_locality_id != initiating_locality_id)
                            {
                                reached_other_locality = true;
                            }
                            return sent;
                        });

                    if (!token_sent)
                    {
                        token_sent = send_dijkstra_termination_token(
                            initiating_locality_id, initiating_locality_id,
                            num_localities, dijkstra_color_);
                    }

                    if (reached_other_locality)
                    {
                        undeliverable_probes = 0;
                    }
                    else
                    {
                        ++undeliverable_probes;
                    }

                    if (token_sent)
                    {
                        LRT_(info).format(
                            "runtime_support::dijkstra_termination_detection: "
                            "wait for token to come back to us.");

                        // wait for token to come back to us
                        dijkstra_cond_->arrive_and_wait(1);
                    }
                    else
                    {
                        // No response will ever arrive to count down the latch;
                        // force it to zero and mark this probe unsuccessful so
                        // another round runs.
                        dijkstra_color_ = true;

                        std::unique_lock<dijkstra_mtx_type> const l(
                            dijkstra_mtx_);
                        [[maybe_unused]] hpx::util::ignore_while_checking<
                            std::unique_lock<dijkstra_mtx_type>> il(&l);
                        dijkstra_cond_->count_down(2);
                    }
                }

                // Rule 3: After the completion of an unsuccessful probe, machine
                // nr.0 initiates a next probe.

                ++count;

                // Decide once whether to probe again and report off that same
                // answer, so the diagnostic can never disagree with the loop.
                reprobe = detail::dijkstra_should_reprobe(dijkstra_color_,
                    undeliverable_probes, max_undeliverable_probes);

                if (reprobe)
                {
                    LRT_(info).format(
                        "runtime_support::dijkstra_termination_detection: "
                        "After the completion of an unsuccessful probe, "
                        "initiate next probe.");
                }
                else if (dijkstra_color_)
                {
                    // Still black and out of undeliverable probes. Report this
                    // loudly rather than blocking shutdown: the caller only
                    // logs the trial count, so giving up here lets the runtime
                    // shut down instead of probing forever. Termination is
                    // abandoned here, not confirmed, which is a deliberate
                    // best-effort relaxation for a ring that is missing a
                    // locality.
                    LRT_(error).format(
                        "runtime_support::dijkstra_termination_detection: "
                        "could not deliver the termination token to any other "
                        "locality in {} consecutive probes (trial {}); giving "
                        "up so shutdown can proceed.",
                        max_undeliverable_probes, count);
                }

            } while (reprobe);

            // We need the lock here to ensure the mutual exclusion of
            // hpx::latch::count_down and hpx::latch::~latch
            std::unique_lock<dijkstra_mtx_type> const l(dijkstra_mtx_);
            [[maybe_unused]] hpx::util::ignore_while_checking<
                std::unique_lock<dijkstra_mtx_type>> il(&l);
            dijkstra_cond_.reset();
        }

        return count;
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
    void runtime_support::shutdown_all(double const timeout)
    {
        if (find_here() != hpx::find_root_locality())
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "runtime_support::shutdown_all",
                "shutdown_all should be invoked on the root locality only");
        }

        // make sure shutdown_all is invoked only once
        if (bool flag = false;
            !shutdown_all_invoked_.compare_exchange_strong(flag, true))
        {
            return;
        }

        LRT_(info).format(
            "runtime_support::shutdown_all: initializing application shutdown");

        applier::applier& appl = hpx::applier::get_applier();
        agas::addressing_service& agas_client = naming::get_agas_client();

        hpx::error_code ec(hpx::throwmode::lightweight);
        agas_client.start_shutdown(ec);

        stop_evaluating_counters(true);
        notify_supervision_of_shutdown();

        // wake up suspended pus
        threads::threadmanager const& tm = appl.get_thread_manager();
        tm.resume();

        std::vector<hpx::id_type> locality_ids = find_all_localities();
        std::size_t count = dijkstra_termination_detection(locality_ids);

        LRT_(info).format("runtime_support::shutdown_all: passed first "
                          "termination detection (count: {}).",
            count);

        // execute registered shutdown functions on all localities
        invoke_shutdown_functions(locality_ids, true);
        invoke_shutdown_functions(locality_ids, false);

        LRT_(info).format(
            "runtime_support::shutdown_all: invoked shutdown functions");

        // Do a second round of termination detection to synchronize with all
        // work that was triggered by the invocation of the shutdown
        // functions.
        count = dijkstra_termination_detection(locality_ids);

        LRT_(info).format("runtime_support::shutdown_all: passed second "
                          "termination detection (count: {}).",
            count);

        // Shut down all localities except the local one, we can't use
        // broadcast here as we have to handle the back parcel in a special
        // way.
        std::ranges::reverse(locality_ids);
        std::uint32_t const locality_id = get_locality_id();
        std::vector<hpx::future<void>> lazy_actions;

        for (hpx::id_type const& id : locality_ids)
        {
            if (locality_id != naming::get_locality_id_from_id(id))
            {
                using components::stubs::runtime_support;
                lazy_actions.emplace_back(
                    runtime_support::shutdown_async(id, timeout));
            }
        }

        wait_all_ignore_disconnected_localities(lazy_actions);

        LRT_(info).format("runtime_support::shutdown_all: all localities have "
                          "been shut down");

        // Now make sure this local locality gets shut down as well.
        // There is no need to respond...
        stop(timeout, hpx::invalid_id, false, false);
    }

    ///////////////////////////////////////////////////////////////////////////
    // initiate system shutdown for all localities
    void runtime_support::terminate_all()
    {
        std::vector<naming::gid_type> locality_ids;
        naming::get_agas_client().get_localities(locality_ids);
        std::ranges::reverse(locality_ids);

        // Terminate all localities except the local one, we can't use
        // broadcast here as we have to handle the back parcel in a special
        // way.
        {
            std::uint32_t const locality_id = get_locality_id();
            std::vector<hpx::future<void>> lazy_actions;

            for (naming::gid_type gid : locality_ids)
            {
                if (locality_id != naming::get_locality_id_from_gid(gid))
                {
                    using components::stubs::runtime_support;
                    hpx::id_type id(
                        gid, hpx::id_type::management_type::unmanaged);
                    lazy_actions.emplace_back(
                        runtime_support::terminate_async(id));
                }
            }

            // Wait for all localities to be stopped, for a limited time only:
            // a locality that ended after a fatal error (it asked for this)
            // doesn't run the terminate action anymore and never answers,
            // and a locality that went away doesn't either. This locality
            // terminates in any case.
            wait_all_ignore_disconnected_localities(
                lazy_actions, std::chrono::seconds(10));
        }

        // now make sure this local locality gets terminated as well.
        terminate(hpx::invalid_id);    //good night
    }

    ///////////////////////////////////////////////////////////////////////////
    // Retrieve configuration information
    util::section runtime_support::get_config()
    {
        return *(get_runtime().get_config().get_section("application"));
    }

    ///////////////////////////////////////////////////////////////////////////
    void runtime_support::destroy_component(
        naming::gid_type const& gid, naming::address const& addr)
    {
        // this deletes it locally, as the component lives here
        components::server::destroy_component(gid, addr);
    }

    /// \brief Force a garbage collection operation in the AGAS layer.
    void runtime_support::garbage_collect()
    {
        naming::get_agas_client().garbage_collect_non_blocking();
    }

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Create the given performance counter instance.
    naming::gid_type runtime_support::create_performance_counter(
        performance_counters::counter_info const& info)
    {
        return performance_counters::detail::create_counter_local(info);
    }

    ///////////////////////////////////////////////////////////////////////////
    void runtime_support::delete_function_lists()
    {
        pre_startup_functions_.clear();
        startup_functions_.clear();
        pre_shutdown_functions_.clear();
        shutdown_functions_.clear();
    }

    void runtime_support::tidy()
    {
        // Only after releasing the components we are allowed to release
        // the modules. This is done in reverse order of loading.
        plugins_.clear();    // unload all plugins
        modules_.clear();    // unload all modules
    }

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Remove the given locality from our connection cache
    void runtime_support::remove_from_connection_cache(
        [[maybe_unused]] naming::gid_type const& gid,
        [[maybe_unused]] parcelset::endpoints_type const& eps,
        [[maybe_unused]] bool const forced)
    {
        runtime_distributed* rt = get_runtime_distributed_ptr();
        if (rt == nullptr)
            return;

#if defined(HPX_HAVE_NETWORKING)
        // instruct our connection cache to drop all connections it is holding
        rt->get_parcel_handler().remove_from_connection_cache(gid, eps, forced);
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
    void runtime_support::run()
    {
        std::unique_lock<std::mutex> l(mtx_);
        stop_called_ = false;
        stop_done_ = false;
        terminated_ = false;
        force_disconnected_ = false;
        shutdown_all_invoked_.store(false);

        // A runtime that runs again runs its shutdown functions again.
        // Relaxed is enough: nothing runs them before the runtime has been
        // started, which happens after this.
        shutdown_sequence_.store(
            shutdown_sequence_state::none, std::memory_order_relaxed);
    }

    void runtime_support::wait()
    {
        std::unique_lock<std::mutex> l(mtx_);
        while (!stop_done_)
        {
            LRT_(info).format("runtime_support: about to enter wait state");
            wait_condition_.wait(l);    //-V1089
            LRT_(info).format("runtime_support: exiting wait state");
        }
    }

    void runtime_support::stop(double timeout, hpx::id_type const& respond_to,
        bool remove_from_remote_caches, bool force_disconnect)
    {
        // Push pending logs before taking the mutex, as cleanup can suspend.
        components::cleanup_logging();

        std::unique_lock<std::mutex> l(mtx_);
        if (!stop_called_)
        {
            HPX_ASSERT(!terminated_);

            // A locality that has been removed by another one stops as
            // removed, also if a concurrent hpx::disconnect() of its own gets
            // here first (see shutdown()): the removing locality has
            // unregistered it, so it can't reach the others anymore to have
            // itself removed from their caches and from AGAS (it would wait
            // for answers that never come).
            if (force_disconnected_)
            {
                remove_from_remote_caches = false;
                force_disconnect = true;
            }

            applier::applier& appl = hpx::applier::get_applier();
            threads::threadmanager& tm = appl.get_thread_manager();
            agas::addressing_service& agas_client = naming::get_agas_client();

            error_code ec(throwmode::lightweight);

            stop_called_ = true;

            // Waiting for all threads below requires supervision services
            // to have ended, this locality may not have been part of any
            // termination detection (e.g. if it disconnects).
            notify_supervision_of_shutdown(force_disconnected_);

            {
                unlock_guard<std::mutex> ul(mtx_);

                if (timeout == -1.0)
                {
                    timeout = 0.0;
                }

                auto const duration_timeout = hpx::chrono::steady_duration(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::duration<double>(timeout)));

                util::runtime_configuration const& cfg =
                    get_runtime().get_config();
                std::size_t const shutdown_check_count =
                    util::get_entry_as<std::size_t>(
                        cfg, "hpx.shutdown_check_count", 10);
                bool const success = util::detail::yield_while_count_timeout(
                    [&tm] {
                        [[maybe_unused]] auto const result =
                            tm.cleanup_terminated(true);
                        return tm.is_busy();
                    },
                    shutdown_check_count, duration_timeout,
                    "runtime_support::stop");

                // If it took longer than expected, kill all suspended threads as
                // well.
                if (!success)
                {
                    // now we have to wait for all threads to be aborted
                    util::detail::yield_while_count_timeout(
                        [&tm] {
                            tm.abort_all_suspended_threads();
                            [[maybe_unused]] auto const result =
                                tm.cleanup_terminated(true);
                            return tm.is_busy();
                        },
                        shutdown_check_count, duration_timeout,
                        "runtime_support::stop");
                }

                // Drop the locality from the partition table.
                naming::gid_type const here = agas_client.get_local_locality();

                // unregister fixed components
#if defined(HPX_HAVE_SUPERVISION)
                auto const& supervision_manager =
                    supervision::get_supervision_manager();
                supervision_manager.unregister_server_instance(ec);
#endif
                agas_client.unregister_server_instances(ec);

                agas_client.unbind_local(
                    appl.get_runtime_support_raw_gid(), ec);

                // the locality removes itself: the caches drop its own
                // endpoints
#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
                parcelset::endpoints_type const& here_endpoints =
                    get_runtime_distributed().endpoints();
#else
                parcelset::endpoints_type const here_endpoints;
#endif

                if (remove_from_remote_caches)
                    remove_locality_from_connection_cache(
                        agas::get_locality(), here_endpoints);

                if (!force_disconnect)
                    agas_client.unregister_locality(here, ec);

                if (remove_from_remote_caches)
                    remove_locality_from_console_connection_cache(
                        agas::get_locality(), here_endpoints);

                if (respond_to)
                {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#if defined(HPX_HAVE_NETWORKING)
                    // respond synchronously
                    using void_lco_type = lcos::base_lco_with_value<void>;
                    using action_type = void_lco_type::set_event_action;
#endif
#else
                    HPX_ASSERT(false);
#endif

                    naming::address addr;
                    if (agas::is_local_address_cached(respond_to, addr))
                    {
                        // this should never happen
                        HPX_ASSERT(false);
                    }
#if defined(HPX_HAVE_NETWORKING)
                    else
                    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
                        // apply remotely, parcel is sent synchronously
                        hpx::detail::post_r_sync<action_type>(
                            HPX_MOVE(addr), respond_to);
#else
                        HPX_ASSERT(false);
#endif
                    }
#endif
                }

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
                // This locality left (hpx::disconnect): all others dropped it
                // from their connection caches above, so none of them sends
                // anything to it anymore, including the replies to the calls
                // it made. A thread that waits for such a reply from now on
                // (e.g. one started by a parcel that arrived after the wait
                // for the threads above) would keep the thread manager busy,
                // and its stop would wait for it forever. Complete these
                // calls, and the ones made from now on, with
                // locality_was_disconnected. The calls this locality received
                // are still answered: the others still receive from it.
                //
                // This is the cutoff for the results of the calls this
                // locality made: a reply that is still on its way is dropped
                // (as it was before when it arrived after the parcel handler
                // stopped, only that the call was never completed then). The
                // remote action may or may not have run.
                //
                // Calls can't be completed earlier: until the others dropped
                // this locality their replies may still arrive. A thread
                // waiting for a reply that never comes keeps the wait for the
                // threads above from ending, as before. If the locality it
                // waits for was found dead, hpx::force_disconnect() completes
                // the call; otherwise a shutdown timeout makes the wait above
                // abort the thread.
                if (remove_from_remote_caches)
                {
                    parcelset::detail::abandon_all_outstanding_calls();
                }
#endif
            }

            stop_done_ = true;
            wait_condition_.notify_all();

            // The main thread notifies stop_condition_, so don't wait if we're
            // on the main thread.
            if (std::this_thread::get_id() != main_thread_id_)
            {
                stop_condition_.wait(l);    // wait for termination //-V1089
            }
        }
    }

    namespace {

        // working around non-copy-ability of packaged_task
        struct indirect_packaged_task
        {
            using packaged_task_type = hpx::packaged_task<void()>;

            indirect_packaged_task()
              : pt(std::make_shared<packaged_task_type>([]() {}))
            {
            }

            hpx::future<void> get_future() const
            {
                return pt->get_future();
            }

            template <typename... Ts>
            void operator()(Ts&&... /* vs */)
            {
                // This needs to be run on a HPX thread
                hpx::post(HPX_MOVE(*pt));
                pt.reset();
            }

            std::shared_ptr<packaged_task_type> pt;
        };

        // Runs 'post' (which sends a notification to another locality with
        // hpx::post_cb, using the write handler it is given) on an HPX thread
        // of its own. Returns a future that becomes ready once the parcel has
        // been sent, or sending it has failed, and that reports an error
        // 'post' throws.
        //
        // hpx::post_cb can take long before it returns: a parcelport may
        // connect to the destination right away (the TCP parcelport does, and
        // synchronously), and a connect to a host that doesn't answer at all
        // (it is down, or the network to it is partitioned) takes as long as
        // the operating system keeps trying. Running it on a thread of its own
        // lets the caller bound its wait from the moment it asks for the
        // notification, and lets the notifications to several localities
        // proceed independently. The thread owns everything it uses, so a
        // caller that stops waiting leaves nothing behind it could refer to.
        //
        // This bounds the wait of the caller only if another worker thread
        // is free to resume it once its time is up: a synchronous connect
        // keeps the worker thread it runs on, so with a single one
        // (--hpx:threads=1), or with as many blocked connects as there are
        // worker threads, the caller waits until the connects give up. Only
        // a connect in the TCP parcelport that doesn't keep its worker thread
        // (asynchronous, or one that suspends between its tries) fixes that,
        // for every parcel sent, not just for these notifications.
        template <typename F>
        hpx::future<void> post_notification(F&& post)
        {
            return hpx::future<void>(
                hpx::async([post = HPX_FORWARD(F, post)]() mutable {
                    indirect_packaged_task ipt;
                    hpx::future<void> sent = ipt.get_future();
                    post(HPX_MOVE(ipt));
                    return sent;
                }));
        }
    }    // namespace

    bool runtime_support::remove_locality(
        hpx::id_type const& locality, error_code& ec)
    {
        agas::addressing_service& agas_client = naming::get_agas_client();
        if (!agas_client.mark_connecting_locality_as_disconnecting(
                locality.get_gid()))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "runtime_support::remove_locality",
                "hpx::force_disconnect can be called to disconnect only a "
                "locality that was connecting late and is not already being "
                "disconnected.");
            return false;
        }

        // A removal that throws must not leave the locality claimed forever,
        // so hand it back as connecting. A retry then repeats the shutdown
        // notification and the cache removal broadcasts, which are idempotent.
        // A removal that fails without throwing needs nothing, because the
        // console connection cache removal below still erases the entry.
        auto release_claim = hpx::experimental::scope_fail([&]() noexcept {
            agas_client.mark_disconnecting_locality_as_connecting(
                locality.get_gid());
        });

        // The connection caches are keyed by the endpoints of the locality
        // that is removed (not by those of this locality, which may be any
        // locality calling hpx::force_disconnect): resolve them while the
        // locality is still registered. If that fails, the caches keep its
        // entries, but it is still recorded as disconnected (the endpoints
        // are null then, and empty ones are used below).
        //
        // The shared pointer keeps the endpoints alive while the locality's
        // cache entry is erased below.
        std::shared_ptr<parcelset::endpoints_type const> resolved_endpoints;
        {
            error_code resolve_ec(throwmode::lightweight);
            resolved_endpoints =
                agas_client.resolve_locality(locality.get_gid(), resolve_ec);
        }
        static parcelset::endpoints_type const no_endpoints;
        parcelset::endpoints_type const& endpoints =
            resolved_endpoints ? *resolved_endpoints : no_endpoints;

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
        // Try to inform the locality that it has been disconnected (ignore
        // any errors), and wait for it to run its (pre-)shutdown functions: it
        // answers stopped once they have run (see shutdown()). Until it is
        // removed below, the functions can still call other localities and
        // get their replies. A locality that removes itself isn't waited for,
        // it can't answer while it waits here.
        using action_type = server::runtime_support::shutdown_action;

        bool const removes_itself = locality == hpx::find_here();
        auto stopped = std::make_shared<hpx::distributed::promise<void>>();
        hpx::future<void> stopped_future = stopped->get_future();
        hpx::id_type const respond_to =
            removes_itself ? hpx::invalid_id : stopped->get_id();

        // Sent on a thread of its own, see post_notification: the locality
        // that is removed is the one most likely not to answer at all
        future<void> sent = post_notification(
            [locality, respond_to](indirect_packaged_task&& ipt) {
                hpx::post_cb(action_type(), locality, HPX_MOVE(ipt), -1.0,
                    respond_to, true);
            });

        // Bounded wait: don't let an unreachable/partitioned locality block
        // forced cleanup indefinitely. Best-effort - ignore timeout/errors.
        // The removed locality uses the same limit, see shutdown().
        auto const deadline =
            std::chrono::steady_clock::now() + force_disconnect_notify_timeout;
        if (sent.wait_until(deadline) == hpx::future_status::ready)
        {
            error_code cb_ec(throwmode::lightweight);
            sent.get(cb_ec);    // swallow any errors

            if (!cb_ec && !removes_itself &&
                stopped_future.wait_until(deadline) ==
                    hpx::future_status::ready)
            {
                error_code stop_ec(throwmode::lightweight);
                stopped_future.get(stop_ec);    // swallow any errors
            }
        }

        // The removed locality may still answer after the wait timed out:
        // keep the promise alive until it does, so that its answer doesn't
        // reach a promise that is gone. If it never answers, the promise is
        // released with the runtime. The future isn't valid anymore once its
        // answer was taken above.
        if (!removes_itself && stopped_future.valid() &&
            !stopped_future.is_ready())
        {
            stopped_future.then(hpx::launch::sync,
                [stopped = HPX_MOVE(stopped)](hpx::future<void>&&) {});
        }
#endif

        remove_locality_from_connection_cache(
            locality.get_gid(), endpoints, true, true);

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
        // The broadcast above reaches the other localities and the console is
        // handled below: a worker calling this drops its own entries here.
        if (!agas::is_console())
        {
            get_runtime_distributed()
                .get_parcel_handler()
                .remove_from_connection_cache(
                    locality.get_gid(), endpoints, true);
        }
#endif

        bool const result =
            agas_client.unregister_locality(locality.get_gid(), ec);

        remove_locality_from_console_connection_cache(
            locality.get_gid(), endpoints, true);

        return result;
    }

    void runtime_support::notify_waiting_main()
    {
        std::unique_lock<std::mutex> l(mtx_);
        if (!stop_called_)
        {
            stop_called_ = true;
            stop_done_ = true;
            wait_condition_.notify_all();

            // The main thread notifies stop_condition_, so don't wait if we're
            // on the main thread.
            if (std::this_thread::get_id() != main_thread_id_)
            {
                // wait for termination
                stop_condition_.wait(l);    //-V1089
            }
        }
    }

    // this will be called after the thread manager has exited
    void runtime_support::stopped()
    {
        std::lock_guard<std::mutex> l(mtx_);
        if (!terminated_)
        {
            terminated_ = true;
            stop_condition_.notify_all();    // finished cleanup/termination
        }
    }

#if defined(HPX_HAVE_NETWORKING)
    namespace {
        void handle_list_parcelports()
        {
            // make sure all output is kept together
            std::ostringstream strm;
            strm << std::string(79, '*') << '\n';
            strm << "locality: " << hpx::get_locality_id() << '\n';

            get_runtime_distributed().get_parcel_handler().list_parcelports(
                strm);

            std::cout << strm.str();
        }
    }    // namespace
#endif

    ///////////////////////////////////////////////////////////////////////////
    int runtime_support::load_components()
    {
        // load components now that AGAS is up
        util::runtime_configuration& ini = get_runtime().get_config();

        // first static components
        ini.load_components_static(components::get_static_module_data());

        // modules loaded dynamically should not register themselves statically
        components::get_initial_static_loading() = false;

        // make sure every component module gets asked for startup/shutdown
        // functions only once
        std::set<std::string> startup_handled;

        // collect additional command-line options
        hpx::program_options::options_description options;
        options.add(get_runtime().get_app_options());

        // then dynamic ones
        agas::addressing_service& client = naming::get_agas_client();
        int const result = load_components(
            ini, client.get_local_locality(), client, options, startup_handled);
        if (result != 0)
        {
            return result;
        }

        if (!load_plugins(ini, options, startup_handled))
        {
            return -2;
        }

#if defined(HPX_HAVE_NETWORKING)
        return util::handle_late_commandline_options(ini, options,
            &hpx::detail::handle_print_bind, &handle_list_parcelports);
#else
        return util::handle_late_commandline_options(
            ini, options, &hpx::detail::handle_print_bind);
#endif
    }

    void runtime_support::call_startup_functions(bool const pre_startup)
    {
        if (pre_startup)
        {
            get_runtime().set_state(hpx::state::pre_startup);
            for (startup_function_type& f : pre_startup_functions_)
            {
                f();
            }
        }
        else
        {
            get_runtime().set_state(hpx::state::startup);
            for (startup_function_type& f : startup_functions_)
            {
                f();
            }
        }
    }

    void runtime_support::call_shutdown_functions(bool const pre_shutdown)
    {
        // The pre-shutdown functions finish before the shutdown functions
        // start, whoever runs them. Every caller runs the pre-shutdown phase
        // first already, for them this finds it done (or waits for it).
        run_shutdown_phase(true);
        if (!pre_shutdown)
        {
            run_shutdown_phase(false);
        }
    }

    void runtime_support::run_shutdown_phase(bool const pre_shutdown)
    {
        // Several shutdown paths can reach a locality at the same time:
        // hpx::finalize() (shutdown_all() calls call_shutdown_functions on
        // every locality, once per phase), hpx::disconnect() of this
        // locality, and hpx::force_disconnect() of another one removing this
        // locality (see shutdown()). Each of them checks the runtime's state
        // first, but the checks can't exclude each other. Claim the phase
        // instead: only the caller that moves shutdown_sequence_ from the
        // state before the phase to the phase's 'running' state runs the
        // list, exactly once.
        auto const running = pre_shutdown ?
            shutdown_sequence_state::pre_shutdown_running :
            shutdown_sequence_state::shutdown_running;
        auto const done = pre_shutdown ?
            shutdown_sequence_state::pre_shutdown_done :
            shutdown_sequence_state::shutdown_done;
        auto expected = pre_shutdown ?
            shutdown_sequence_state::none :
            shutdown_sequence_state::pre_shutdown_done;

        // Acquire on success: the owner of the previous phase released its
        // effects with its 'done' store, this phase's callbacks have to see
        // them. Acquire on failure as well, it may already read 'done' and
        // skip the wait below.
        if (!shutdown_sequence_.compare_exchange_strong(expected, running,
                std::memory_order_acquire, std::memory_order_acquire))
        {
            // Another caller runs (or has run) this phase. Wait for it
            // instead of returning right away: the callers continue tearing
            // down the runtime (hpx::disconnect() and hpx::force_disconnect()
            // stop it next), which must not happen while the callbacks still
            // run. Yield (and suspend) while waiting, the owner may need this
            // worker thread. No lock is held here. Acquire pairs with the
            // owner's release store, so the waiter sees all the callbacks
            // did. Callers always run the pre-shutdown phase first, so
            // 'expected' is past 'none' only if the phase has been claimed.
            if (expected < done)
            {
                hpx::util::yield_while(
                    [&] {
                        return shutdown_sequence_.load(
                                   std::memory_order_acquire) < done;
                    },
                    "runtime_support::call_shutdown_functions");
            }
            return;
        }

        runtime& rt = get_runtime();
        rt.set_state(
            pre_shutdown ? hpx::state::pre_shutdown : hpx::state::shutdown);

        // Functions can still be registered while the list runs: a function
        // of the list may register one, and another thread may, e.g. a
        // supervision init() running while this locality disconnects. They
        // are added under globals_mtx_ (see add_shutdown_function()), so the
        // list is taken out under the same lock and run outside of it (a
        // function may register another one, which takes the lock). Repeat
        // until nothing was added meanwhile: a function registered while the
        // list runs still runs in this phase, after the ones before it.
        std::list<shutdown_function_type>& functions =
            pre_shutdown ? pre_shutdown_functions_ : shutdown_functions_;
        while (true)
        {
            std::list<shutdown_function_type> to_run;
            {
                std::lock_guard<hpx::spinlock> l(globals_mtx_);
                if (functions.empty())
                {
                    break;
                }
                to_run.splice(to_run.end(), functions);
            }

            for (shutdown_function_type& f : to_run)
            {
                try
                {
                    f();
                }
                catch (...)
                {
                    rt.report_error(std::current_exception());
                }
            }
        }

        // Release: whoever waits for this phase (or claims the next one)
        // sees everything the callbacks did.
        shutdown_sequence_.store(done, std::memory_order_release);
    }

    void runtime_support::remove_locality_from_connection_cache(
        [[maybe_unused]] hpx::naming::gid_type const& locality,
        [[maybe_unused]] parcelset::endpoints_type const& endpoints,
        [[maybe_unused]] bool const skip_current,
        [[maybe_unused]] bool const forced)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#if defined(HPX_HAVE_NETWORKING)
        runtime_distributed const* rtd = get_runtime_distributed_ptr();
        if (rtd == nullptr)
            return;

        std::vector<hpx::id_type> const locality_ids = find_remote_localities();

        using action_type =
            server::runtime_support::remove_from_connection_cache_action;

        std::vector<future<void>> callbacks;
        callbacks.reserve(locality_ids.size());

        for (hpx::id_type const& id : locality_ids)
        {
            // console is handled separately
            std::uint32_t const locality_id =
                naming::get_locality_id_from_id(id);
            if (locality_id == 0)
                continue;

            // optionally skip the locality that is to be removed
            if (skip_current && locality == id.get_gid())
                continue;

            // A locality that was disconnected already (e.g. by a concurrent
            // hpx::force_disconnect() that has not unregistered it yet) has
            // dropped its connection caches, and can't be reached anymore.
            if (parcelset::locality_was_disconnected(locality_id))
                continue;

            // Sent on a thread of its own, see post_notification, so that the
            // deadline below bounds sending it as well
            callbacks.emplace_back(
                post_notification([id, locality, endpoints, forced](
                                      indirect_packaged_task&& ipt) {
                    try
                    {
                        hpx::post_cb(action_type(), id, HPX_MOVE(ipt), locality,
                            endpoints, forced);
                    }
                    catch (hpx::exception const& e)
                    {
                        // The locality was registered when the list above
                        // was made. If it can't be resolved anymore, it has
                        // disconnected since (for instance, it calls
                        // hpx::disconnect at the same time as this
                        // locality): it has no connections to drop anymore.
                        // AGAS reports such a locality as unknown
                        // (bad_parameter) until this locality has recorded
                        // its disconnect (a destination recorded as
                        // disconnected completes the callback with
                        // locality_was_disconnected instead of throwing).
                        // Report both the same way, so the wait below
                        // ignores this locality.
                        if (e.get_error() != hpx::error::bad_parameter)
                        {
                            throw;
                        }
                        HPX_THROW_EXCEPTION(
                            hpx::error::locality_was_disconnected,
                            "runtime_support::"
                            "remove_locality_from_connection_cache",
                            "locality {} has disconnected already",
                            naming::get_locality_id_from_id(id));
                    }
                }));
        }

        // Each callback completes once the request was sent, or failed to be
        // sent, to its locality. A locality that went away without having been
        // disconnected (it crashed, or the network to it is gone) may keep its
        // request from being sent for a long time, depending on the
        // parcelport. That must not block the removal of an unrelated locality
        // (hpx::force_disconnect()) or a locality that disconnects itself
        // (hpx::disconnect()): the request only lets the other localities drop
        // their cached connections early, a locality that doesn't get it in
        // time drops them once they fail.
        std::size_t const notified = callbacks.size();
        if (std::size_t const unanswered =
                wait_all_ignore_disconnected_localities(
                    callbacks, connection_cache_removal_timeout);
            unanswered != 0)
        {
            LRT_(warning).format(
                "runtime_support::remove_locality_from_connection_cache: "
                "could not notify {} of {} localities of the removal of "
                "locality {} in time, continuing without them",
                unanswered, notified,
                naming::get_locality_id_from_gid(locality));
        }
#endif
#else
        HPX_ASSERT(false);
#endif
    }

    void runtime_support::remove_locality_from_console_connection_cache(
        [[maybe_unused]] hpx::naming::gid_type const& locality,
        [[maybe_unused]] parcelset::endpoints_type const& endpoints,
        [[maybe_unused]] bool const forced)
    {
        runtime_distributed* rtd = get_runtime_distributed_ptr();
        if (rtd == nullptr)
            return;

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#if defined(HPX_HAVE_NETWORKING)
        if (agas::is_console())
        {
            // do it locally, if possible
            rtd->get_parcel_handler().remove_from_connection_cache(
                locality, endpoints, forced);
            return;
        }

        using action_type =
            server::runtime_support::remove_from_connection_cache_action;

        // handle console separately, on a thread of its own (see
        // post_notification)
        id_type const id = naming::get_id_from_locality_id(0);
        future<void> const callback = post_notification(
            [id, locality, endpoints, forced](indirect_packaged_task&& ipt) {
                hpx::post_cb(action_type(), id, HPX_MOVE(ipt), locality,
                    endpoints, forced);
            });

        // Bounded for the same reason as the broadcast in
        // remove_locality_from_connection_cache: a console that doesn't get
        // the request in time drops its cached connection once it fails. Any
        // error is ignored, as before (also one sending it reports).
        if (callback.wait_for(connection_cache_removal_timeout) !=
            hpx::future_status::ready)
        {
            LRT_(warning).format(
                "runtime_support::remove_locality_from_console_connection_"
                "cache: could not notify the console of the removal of "
                "locality {} in time, continuing without it",
                naming::get_locality_id_from_gid(locality));
        }
#endif
#else
        HPX_ASSERT(false);
#endif
    }

///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_NETWORKING)
    void runtime_support::register_message_handler(
        char const* message_handler_type, char const* action, error_code& ec)
    {
        // locate the factory for the requested plugin type
        using plugin_map_scoped_lock = std::unique_lock<plugin_map_mutex_type>;
        plugin_map_scoped_lock l(p_mtx_);

        plugin_map_type::const_iterator const it =
            plugins_.find(message_handler_type);
        if (it == plugins_.end() || !it->second.first)
        {
            l.unlock();
            if (ec.category() != hpx::get_lightweight_hpx_category() &&
                ec.category() != hpx::get_lightweight_hpx_rethrow_category())
            {
                // we don't know anything about this component
                HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                    "runtime_support::create_message_handler",
                    "attempt to create message handler plugin instance of "
                    "invalid/unknown type: {}",
                    message_handler_type);
            }
            else
            {
                // lightweight error handling
                HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                    "runtime_support::create_message_handler",
                    "attempt to create message handler plugin instance of "
                    "invalid/unknown type");
            }
            return;
        }

        l.unlock();

        // create new component instance
        std::shared_ptr<plugins::message_handler_factory_base> const factory(
            std::static_pointer_cast<plugins::message_handler_factory_base>(
                it->second.first));

        factory->register_action(action, ec);

        if (ec)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                "runtime_support::register_message_handler",
                "couldn't register action '{}' for message handler plugin of "
                "type: {}",
                action, message_handler_type);
            return;
        }

        if (&ec != &throws)
            ec = make_success_code();

        // log result if requested
        LRT_(info).format(
            "successfully registered message handler plugin of type: {}",
            message_handler_type);
    }

    parcelset::policies::message_handler*
    runtime_support::create_message_handler(char const* message_handler_type,
        char const* action, parcelset::parcelport* pp,
        std::size_t const num_messages, std::size_t const interval,
        error_code& ec)
    {
        // locate the factory for the requested plugin type
        using plugin_map_scoped_lock = std::unique_lock<plugin_map_mutex_type>;
        plugin_map_scoped_lock l(p_mtx_);

        plugin_map_type::const_iterator const it =
            plugins_.find(message_handler_type);
        if (it == plugins_.end() || !it->second.first)
        {
            l.unlock();
            if (ec.category() != hpx::get_lightweight_hpx_category() &&
                ec.category() != hpx::get_lightweight_hpx_rethrow_category())
            {
                // we don't know anything about this component
                HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                    "runtime_support::create_message_handler",
                    "attempt to create message handler plugin instance of "
                    "invalid/unknown type: {}",
                    message_handler_type);
            }
            else
            {
                // lightweight error handling
                HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                    "runtime_support::create_message_handler",
                    "attempt to create message handler plugin instance of "
                    "invalid/unknown type");
            }
            return nullptr;
        }

        l.unlock();

        // create new component instance
        std::shared_ptr<plugins::message_handler_factory_base> const factory(
            std::static_pointer_cast<plugins::message_handler_factory_base>(
                it->second.first));

        parcelset::policies::message_handler* mh =
            factory->create(action, pp, num_messages, interval);
        if (nullptr == mh)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                "runtime_support::create_message_handler",
                "couldn't create message handler plugin of type: {}",
                message_handler_type);
            return nullptr;
        }

        if (&ec != &throws)
            ec = make_success_code();

        // log result if requested
        LRT_(info).format(
            "successfully created message handler plugin of type: {}",
            message_handler_type);
        return mh;
    }

    serialization::binary_filter* runtime_support::create_binary_filter(
        char const* binary_filter_type, bool const compress,
        serialization::binary_filter* next_filter, error_code& ec)
    {
        // locate the factory for the requested plugin type
        using plugin_map_scoped_lock = std::unique_lock<plugin_map_mutex_type>;
        plugin_map_scoped_lock l(p_mtx_);

        plugin_map_type::const_iterator const it =
            plugins_.find(binary_filter_type);
        if (it == plugins_.end() || !it->second.first)
        {
            l.unlock();
            // we don't know anything about this component
            HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                "runtime_support::create_binary_filter",
                "attempt to create binary filter plugin instance of "
                "invalid/unknown type: {}",
                binary_filter_type);
            return nullptr;
        }

        l.unlock();

        // create new component instance
        std::shared_ptr<plugins::binary_filter_factory_base> const factory(
            std::static_pointer_cast<plugins::binary_filter_factory_base>(
                it->second.first));

        serialization::binary_filter* bf =
            factory->create(compress, next_filter);
        if (nullptr == bf)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                "runtime_support::create_binary_filter",
                "couldn't create binary filter plugin of type: {}",
                binary_filter_type);
            return nullptr;
        }

        if (&ec != &throws)
            ec = make_success_code();

        // log result if requested
        LRT_(info).format(
            "successfully created binary filter handler plugin of type: {}",
            binary_filter_type);
        return bf;
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    bool runtime_support::load_component_static(util::section& ini,
        std::string const& instance, std::string const& component,
        filesystem::path const& lib, naming::gid_type const& /* prefix */,
        agas::addressing_service& /* agas_client */, bool /* isdefault */,
        bool /* isenabled */,
        hpx::program_options::options_description& options,
        std::set<std::string>& startup_handled)
    {
        try
        {
            // initialize the factory instance using the preferences from the
            // ini files
            util::section const* component_ini = nullptr;
            std::string const component_section("hpx.components." + instance);
            if (ini.has_section(component_section))
                component_ini = ini.get_section(component_section);

            if (nullptr == component_ini ||
                "0" == component_ini->get_entry("no_factory", "0"))
            {
                util::plugin::get_plugins_list_type f;
                if (!components::get_static_factory(instance, f))
                {
                    LRT_(warning).format(
                        "static loading failed: {}: {}: couldn't find factory "
                        "in global static factory map",
                        hpx::filesystem::to_string(lib), instance);
                    return false;
                }

                LRT_(info).format("static loading succeeded: {}: {}",
                    hpx::filesystem::to_string(lib), instance);
            }

            // make sure startup/shutdown registration is called once for each
            // module, same for plugins
            if (!startup_handled.contains(component))
            {
                error_code ec(throwmode::lightweight);
                startup_handled.insert(component);
                load_commandline_options_static(component, options, ec);
                if (ec)
                    ec = error_code(throwmode::lightweight);
                load_startup_shutdown_functions_static(component, ec);
            }
        }
        catch (hpx::exception const&)
        {
            throw;
        }
        catch (std::logic_error const& e)
        {
            LRT_(warning).format("static loading failed: {}: {}: {}",
                hpx::filesystem::to_string(lib), instance, e.what());
            return false;
        }
        catch (std::exception const& e)
        {
            LRT_(warning).format("static loading failed: {}: {}: {}",
                hpx::filesystem::to_string(lib), instance, e.what());
            return false;
        }
        return true;    // component got loaded
    }

    ///////////////////////////////////////////////////////////////////////////
    // Static equivalent of load_plugin. Looks up the statically registered
    // plugin_factory_base getter by instance name and inserts the resulting
    // factory into plugins_. Commandline options and startup/shutdown
    // functions are handled via the existing component-side static helpers,
    // which are agnostic to whether the module is a component or a plugin.
    bool runtime_support::load_plugin_static(util::section& ini,
        std::string const& instance, std::string const& plugin,
        bool const isenabled,
        hpx::program_options::options_description& options,
        std::set<std::string>& startup_handled)
    {
        try
        {
            util::section const* glob_ini = nullptr;
            if (ini.has_section("settings"))
                glob_ini = ini.get_section("settings");

            util::section const* plugin_ini = nullptr;
            std::string const plugin_section("hpx.plugins." + instance);
            if (ini.has_section(plugin_section))
                plugin_ini = ini.get_section(plugin_section);

            error_code ec(throwmode::lightweight);
            if (nullptr == plugin_ini ||
                "0" == plugin_ini->get_entry("no_factory", "0"))
            {
                util::plugin::get_plugins_list_type get_factory;
                if (!components::get_static_plugin_factory(
                        instance, get_factory))
                {
                    LRT_(warning).format(
                        "static loading of plugin factory failed: {}: "
                        "couldn't find factory in global static plugin "
                        "factory map",
                        instance);
                    return false;
                }

                hpx::util::plugin::static_plugin_factory<
                    plugins::plugin_factory_base> const pf(get_factory);

                std::shared_ptr<plugins::plugin_factory_base> const f(
                    pf.create(instance, ec, glob_ini, plugin_ini, isenabled));
                if (!ec)
                {
                    plugin_factory_type data(f, isenabled);
                    std::pair<plugin_map_type::iterator, bool> const p =
                        plugins_.insert(
                            plugin_map_type::value_type(instance, data));

                    if (!p.second)
                    {
                        LRT_(fatal).format(
                            "duplicate plugin type: {}", instance);
                        return false;
                    }

                    LRT_(info).format(
                        "static loading of plugin succeeded: {}", instance);
                }
                else
                {
                    LRT_(warning).format(
                        "static loading of plugin factory failed: {}: {}",
                        instance, get_error_what(ec));
                    return false;
                }
            }

            // Module-scoped startup/shutdown + commandline registration runs
            // at most once per module. Plugin modules feed the same static
            // commandline/startup maps as components via the shared
            // HPX_REGISTER_COMMANDLINE_OPTIONS / HPX_REGISTER_STARTUP_SHUTDOWN
            // macros, so the component-side helpers work unchanged.
            if (!startup_handled.contains(plugin))
            {
                startup_handled.insert(plugin);
                load_commandline_options_static(plugin, options, ec);
                if (ec)
                    ec = error_code(throwmode::lightweight);
                load_startup_shutdown_functions_static(plugin, ec);
            }
        }
        catch (hpx::exception const&)
        {
            throw;
        }
        catch (std::logic_error const& e)
        {
            LRT_(warning).format(
                "static loading of plugin failed: {}: {}", instance, e.what());
            return false;
        }
        catch (std::exception const& e)
        {
            LRT_(warning).format(
                "static loading of plugin failed: {}: {}", instance, e.what());
            return false;
        }
        return true;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Load all components from the ini files found in the configuration
    int runtime_support::load_components(util::section& ini,
        naming::gid_type const& prefix, agas::addressing_service& agas_client,
        hpx::program_options::options_description& options,
        std::set<std::string>& startup_handled)
    {
        // load all components as described in the configuration information
        if (!ini.has_section("hpx.components"))
        {
            LRT_(info).format(
                "No components found/loaded, HPX will be mostly non-functional "
                "(no section [hpx.components] found).");
            return 0;    // no components to load
        }

        // each shared library containing components may have an ini section
        //
        // # mandatory section describing the component module
        // [hpx.components.instance_name]
        //  name = ...           # the name of this component module
        //  path = ...           # the path where to find this component module
        //  enabled = false      # optional (default is assumed to be true)
        //  static = false       # optional (default is assumed to be false)
        //
        // # optional section defining additional properties for this module
        // [hpx.components.instance_name.settings]
        //  key = value
        //
        util::section* sec = ini.get_section("hpx.components");
        if (nullptr == sec)
        {
            LRT_(error).format("nullptr section found");
            return 0;    // something bad happened
        }

        util::section::section_map const& s = sec->get_sections();
        using iterator = util::section::section_map::const_iterator;
        iterator end = s.end();
        for (iterator i = s.begin(); i != end; ++i)
        {
            namespace fs = filesystem;

            // the section name is the instance name of the component
            util::section const& sect = i->second;
            std::string instance(sect.get_name());
            std::string component;

            if (sect.has_entry("name"))
                component = sect.get_entry("name");
            else
                component = instance;

            bool isenabled = true;
            if (sect.has_entry("enabled"))
            {
                std::string tmp = sect.get_entry("enabled");
                hpx::string_util::to_lower(tmp);
                if (tmp == "no" || tmp == "false" || tmp == "0")
                {
                    LRT_(info).format(
                        "component factory disabled: {}", instance);
                    isenabled = false;    // this component has been disabled
                }
            }

            // test whether this component section was generated
            bool isdefault = false;
            if (sect.has_entry("isdefault"))
            {
                std::string tmp = sect.get_entry("isdefault");
                hpx::string_util::to_lower(tmp);
                if (tmp == "true")
                    isdefault = true;
            }

            try
            {
                fs::path lib;
                std::string component_path;
                if (sect.has_entry("path"))
                    component_path = sect.get_entry("path");
                else
                    component_path = HPX_DEFAULT_COMPONENT_PATH;

                hpx::string_util::char_separator sep(HPX_INI_PATH_DELIMITER);
                hpx::string_util::tokenizer tokens(component_path, sep);
                std::error_code fsec;
                for (auto it = tokens.begin(); it != tokens.end(); ++it)
                {
                    lib = fs::path(*it);
                    fs::path lib_path =
                        lib / std::string(HPX_MAKE_DLL_STRING(component));
                    if (fs::exists(lib_path, fsec))
                    {
                        break;
                    }
                    lib.clear();
                }

                if (sect.get_entry("static", "0") == "1")
                {
                    load_component_static(ini, instance, component, lib, prefix,
                        agas_client, isdefault, isenabled, options,
                        startup_handled);
                }
                else
                {
#if defined(HPX_HAVE_STATIC_LINKING)
                    HPX_THROW_EXCEPTION(hpx::error::service_unavailable,
                        "runtime_support::load_components",
                        "static linking configuration does not support dynamic "
                        "loading of component '{}'",
                        instance);
#else
                    load_component_dynamic(ini, instance, component, lib,
                        prefix, agas_client, isdefault, isenabled, options,
                        startup_handled);
#endif
                }
            }
            catch (hpx::exception const& e)
            {
                LRT_(warning).format(
                    "caught exception while loading {}, {}: {}", instance,
                    e.get_error_code().get_message(), e.what());
                if (e.get_error_code().value() ==
                    hpx::error::commandline_option_error)
                {
                    std::cerr << "runtime_support::load_components: "
                              << "invalid command line option(s) to "
                              << instance << " component: " << e.what()
                              << std::endl;
                }
            }
        }    // for

        return 0;
    }

    ///////////////////////////////////////////////////////////////////////////
    bool runtime_support::load_startup_shutdown_functions_static(
        std::string const& mod, error_code& ec)
    {
        try
        {
            // get the factory, may fail
            util::plugin::get_plugins_list_type f;
            if (!components::get_static_startup_shutdown(mod, f))
            {
                LRT_(debug).format(
                    "static loading of startup/shutdown functions failed: {}: "
                    "couldn't find module in global static startup/shutdown "
                    "functions data map",
                    mod);
                return false;
            }

            util::plugin::static_plugin_factory<
                component_startup_shutdown_base> const pf(f);

            // create the startup_shutdown object
            std::shared_ptr<component_startup_shutdown_base> const
                startup_shutdown(pf.create("startup_shutdown", ec));
            if (ec)
            {
                LRT_(debug).format("static loading of startup/shutdown "
                                   "functions failed: {}: {}",
                    mod, get_error_what(ec));
                return false;
            }

            startup_function_type startup;
            bool pre_startup = true;
            if (startup_shutdown->get_startup_function(startup, pre_startup))
            {
                if (!startup.empty())
                {
                    if (pre_startup)
                    {
                        pre_startup_functions_.push_back(HPX_MOVE(startup));
                    }
                    else
                    {
                        startup_functions_.push_back(HPX_MOVE(startup));
                    }
                }
            }

            shutdown_function_type shutdown;
            bool pre_shutdown = false;
            if (startup_shutdown->get_shutdown_function(shutdown, pre_shutdown))
            {
                if (!shutdown.empty())
                {
                    if (pre_shutdown)
                    {
                        pre_shutdown_functions_.push_back(HPX_MOVE(shutdown));
                    }
                    else
                    {
                        shutdown_functions_.push_back(HPX_MOVE(shutdown));
                    }
                }
            }
        }
        catch (hpx::exception const&)
        {
            throw;
        }
        catch (std::logic_error const& e)
        {
            LRT_(debug).format(
                "static loading of startup/shutdown functions failed: {}: {}",
                mod, e.what());
            return false;
        }
        catch (std::exception const& e)
        {
            LRT_(debug).format(
                "static loading of startup/shutdown functions failed: {}: {}",
                mod, e.what());
            return false;
        }
        return true;    // startup/shutdown functions got registered
    }

    ///////////////////////////////////////////////////////////////////////////
    bool runtime_support::load_commandline_options_static(
        std::string const& mod,
        hpx::program_options::options_description& options, error_code& ec)
    {
        try
        {
            util::plugin::get_plugins_list_type f;
            if (!components::get_static_commandline(mod, f))
            {
                LRT_(debug).format("static loading of command-line options "
                                   "failed: {}: couldn't find module in global "
                                   "static command line data map",
                    mod);
                return false;
            }

            // get the factory, may fail
            hpx::util::plugin::static_plugin_factory<
                component_commandline_base> const pf(f);

            // create the startup_shutdown object
            std::shared_ptr<component_commandline_base> const
                commandline_options(pf.create("commandline_options", ec));
            if (ec)
            {
                LRT_(debug).format(
                    "static loading of command-line options failed: {}: {}",
                    mod, get_error_what(ec));
                return false;
            }

            options.add(commandline_options->add_commandline_options());
        }
        catch (hpx::exception const&)
        {
            throw;
        }
        catch (std::logic_error const& e)
        {
            LRT_(debug).format(
                "static loading of command-line options failed: {}: {}", mod,
                e.what());
            return false;
        }
        catch (std::exception const& e)
        {
            LRT_(debug).format(
                "static loading of command-line options failed: {}: {}", mod,
                e.what());
            return false;
        }
        return true;    // startup/shutdown functions got registered
    }

#if !defined(HPX_HAVE_STATIC_LINKING)
    bool runtime_support::load_component_dynamic(util::section& ini,
        std::string const& instance, std::string const& component,
        filesystem::path lib, naming::gid_type const& prefix,
        agas::addressing_service& agas_client, bool const isdefault,
        bool const isenabled,
        hpx::program_options::options_description& options,
        std::set<std::string>& startup_handled)
    {
        modules_map_type::iterator const it =
            modules_.find(HPX_MANGLE_STRING(component));
        if (it != modules_.cend())
        {
            // use loaded module, instantiate the requested factory
            return load_component(it->second, ini, instance, component, lib,
                prefix, agas_client, isdefault, isenabled, options,
                startup_handled);
        }

        // first, try using the path as the full path to the library
        error_code ec(throwmode::lightweight);
        hpx::util::plugin::dll d(
            hpx::filesystem::to_string(lib), HPX_MANGLE_STRING(component));
        d.load_library(ec);
        if (ec)
        {
            // build path to component to load
            std::string const libname(HPX_MAKE_DLL_STRING(component));
            lib /= filesystem::path(libname);
            d.load_library(ec);
            if (ec)
            {
                LRT_(warning).format("dynamic loading failed: {}: {}: {}",
                    hpx::filesystem::to_string(lib), instance,
                    get_error_what(ec));
                return false;    // next please :-P
            }
        }

        // now, instantiate the requested factory
        if (!load_component(d, ini, instance, component, lib, prefix,
                agas_client, isdefault, isenabled, options, startup_handled))
        {
            return false;    // next please :-P
        }

        modules_.emplace(HPX_MANGLE_STRING(component), d);
        return true;
    }

    bool runtime_support::load_startup_shutdown_functions(
        hpx::util::plugin::dll& d, error_code& ec)
    {
        try
        {
            // get the factory, may fail
            hpx::util::plugin::plugin_factory<
                component_startup_shutdown_base> const pf(d,
                "startup_shutdown");

            // create the startup_shutdown object
            std::shared_ptr<component_startup_shutdown_base> const
                startup_shutdown(pf.create("startup_shutdown", ec));
            if (ec)
            {
                LRT_(debug).format(
                    "loading of startup/shutdown functions failed: {}: {}",
                    d.get_name(), get_error_what(ec));
                return false;
            }

            startup_function_type startup;
            bool pre_startup = true;
            if (startup_shutdown->get_startup_function(startup, pre_startup))
            {
                if (pre_startup)
                    pre_startup_functions_.push_back(HPX_MOVE(startup));
                else
                    startup_functions_.push_back(HPX_MOVE(startup));
            }

            shutdown_function_type shutdown;
            bool pre_shutdown = false;
            if (startup_shutdown->get_shutdown_function(shutdown, pre_shutdown))
            {
                if (pre_shutdown)
                    pre_shutdown_functions_.push_back(HPX_MOVE(shutdown));
                else
                    shutdown_functions_.push_back(HPX_MOVE(shutdown));
            }
        }
        catch (hpx::exception const&)
        {
            throw;
        }
        catch (std::logic_error const& e)
        {
            LRT_(debug).format(
                "loading of startup/shutdown functions failed: {}: {}",
                d.get_name(), e.what());
            return false;
        }
        catch (std::exception const& e)
        {
            LRT_(debug).format(
                "loading of startup/shutdown functions failed: {}: {}",
                d.get_name(), e.what());
            return false;
        }
        return true;    // startup/shutdown functions got registered
    }

    bool runtime_support::load_commandline_options(hpx::util::plugin::dll& d,
        hpx::program_options::options_description& options, error_code& ec)
    {
        try
        {
            // get the factory, may fail
            hpx::util::plugin::plugin_factory<component_commandline_base> const
                pf(d, "commandline_options");

            // create the startup_shutdown object
            std::shared_ptr<component_commandline_base> const
                commandline_options(pf.create("commandline_options", ec));
            if (ec)
            {
                LRT_(debug).format(
                    "loading of command-line options failed: {}: {}",
                    d.get_name(), get_error_what(ec));
                return false;
            }

            options.add(commandline_options->add_commandline_options());
        }
        catch (hpx::exception const&)
        {
            throw;
        }
        catch (std::logic_error const& e)
        {
            LRT_(debug).format("loading of command-line options failed: {}: {}",
                d.get_name(), e.what());
            return false;
        }
        catch (std::exception const& e)
        {
            LRT_(debug).format("loading of command-line options failed: {}: {}",
                d.get_name(), e.what());
            return false;
        }
        return true;    // startup/shutdown functions got registered
    }

    ///////////////////////////////////////////////////////////////////////////
    bool runtime_support::load_component(
        [[maybe_unused]] hpx::util::plugin::dll& d,
        [[maybe_unused]] util::section& ini,
        [[maybe_unused]] std::string const& instance,
        std::string const& /* component */,
        [[maybe_unused]] filesystem::path const& lib,
        naming::gid_type const& /* prefix */,
        agas::addressing_service& /* agas_client */, bool /* isdefault */,
        bool /* isenabled */,
        [[maybe_unused]] hpx::program_options::options_description& options,
        [[maybe_unused]] std::set<std::string>& startup_handled)
    {
#if defined(HPX_COMPUTE_DEVICE_CODE)
        return false;
#else
        try
        {
            // initialize the factory instance using the preferences from the
            // ini files
            util::section const* component_ini = nullptr;
            if (std::string const component_section(
                    "hpx.components." + instance);
                ini.has_section(component_section))
            {
                component_ini = ini.get_section(component_section);
            }

            if (nullptr == component_ini ||
                "0" == component_ini->get_entry("no_factory", "0"))
            {
                // get the factory
                hpx::util::plugin::plugin_factory<component_factory_base> pf(
                    d, "factory");

                LRT_(info).format("dynamic loading succeeded: {}: {}",
                    hpx::filesystem::to_string(lib), instance);
            }

            // make sure startup/shutdown registration is called once for each
            // module, same for plugins
            if (!startup_handled.contains(d.get_name()))
            {
                error_code ec(throwmode::lightweight);
                startup_handled.insert(d.get_name());
                load_commandline_options(d, options, ec);
                if (ec)
                    ec = error_code(throwmode::lightweight);
                load_startup_shutdown_functions(d, ec);
            }
        }
        catch (hpx::exception const&)
        {
            throw;
        }
        catch (std::logic_error const& e)
        {
            LRT_(warning).format("dynamic loading failed: {}: {}: {}",
                hpx::filesystem::to_string(lib), instance, e.what());
            return false;
        }
        catch (std::exception const& e)
        {
            LRT_(warning).format("dynamic loading failed: {}: {}: {}",
                hpx::filesystem::to_string(lib), instance, e.what());
            return false;
        }
        return true;    // component got loaded
#endif
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // Load all components from the ini files found in the configuration
    bool runtime_support::load_plugins(util::section& ini,
        [[maybe_unused]] hpx::program_options::options_description& options,
        [[maybe_unused]] std::set<std::string>& startup_handled)
    {
        // load all components as described in the configuration information
        if (!ini.has_section("hpx.plugins"))
        {
            LRT_(info).format("No plugins found/loaded.");
            return true;    // no plugins to load
        }

        // each shared library containing components may have an ini section
        //
        // # mandatory section describing the component module
        // [hpx.plugins.instance_name]
        //  name = ...           # the name of this component module
        //  path = ...           # the path where to find this component module
        //  enabled = false      # optional (default is assumed to be true)
        //  static = false       # optional (default is assumed to be false)
        //
        // # optional section defining additional properties for this module
        // [hpx.plugins.instance_name.settings]
        //  key = value
        //
        util::section* sec = ini.get_section("hpx.plugins");
        if (nullptr == sec)
        {
            LRT_(error).format("nullptr section found");
            return false;    // something bad happened
        }

        util::section::section_map const& s = sec->get_sections();
        using iterator = util::section::section_map::const_iterator;
        iterator end = s.end();
        for (iterator i = s.begin(); i != end; ++i)
        {
            namespace fs = filesystem;

            // the section name is the instance name of the component
            util::section const& sect = i->second;
            std::string instance(sect.get_name());
            std::string component;

            if (i->second.has_entry("name"))
                component = sect.get_entry("name");
            else
                component = instance;

            bool isenabled = true;
            if (sect.has_entry("enabled"))
            {
                std::string tmp = sect.get_entry("enabled");
                hpx::string_util::to_lower(tmp);
                if (tmp == "no" || tmp == "false" || tmp == "0")
                {
                    LRT_(info).format("plugin factory disabled: {}", instance);
                    isenabled = false;    // this component has been disabled
                }
            }

            try
            {
                fs::path lib;
                std::string component_path;
                if (sect.has_entry("path"))
                    component_path = sect.get_entry("path");
                else
                    component_path = HPX_DEFAULT_COMPONENT_PATH;

                hpx::string_util::char_separator sep(HPX_INI_PATH_DELIMITER);
                hpx::string_util::tokenizer tokens(component_path, sep);
                std::error_code fsec;
                for (auto it = tokens.begin(); it != tokens.end(); ++it)
                {
                    lib = fs::path(*it);
                    fs::path lib_path =
                        lib / std::string(HPX_MAKE_DLL_STRING(component));
                    if (fs::exists(lib_path, fsec))
                    {
                        break;
                    }
                    lib.clear();
                }

                if (sect.get_entry("static", "0") == "1")
                {
                    load_plugin_static(ini, instance, component, isenabled,
                        options, startup_handled);
                }
                else
                {
#if defined(HPX_HAVE_STATIC_LINKING)
                    HPX_THROW_EXCEPTION(hpx::error::service_unavailable,
                        "runtime_support::load_plugins",
                        "static linking configuration does not support dynamic "
                        "loading of plugin '{}'",
                        instance);
#else
                    // first, try using the path as the full path to the library
                    load_plugin_dynamic(ini, instance, component, lib,
                        isenabled, options, startup_handled);
#endif
                }
            }
            catch (hpx::exception const& e)
            {
                LRT_(warning).format(
                    "caught exception while loading {}, {}: {}", instance,
                    e.get_error_code().get_message(), e.what());
                if (e.get_error_code().value() ==
                    hpx::error::commandline_option_error)
                {
                    std::cerr << "runtime_support::load_plugins: "
                              << "invalid command line option(s) to "
                              << instance << " component: " << e.what()
                              << std::endl;
                }
            }
        }    // for
        return true;
    }

#if !defined(HPX_HAVE_STATIC_LINKING)
    bool runtime_support::load_plugin(hpx::util::plugin::dll& d,
        util::section& ini, std::string const& instance,
        std::string const& /* plugin */, filesystem::path const& lib,
        bool const isenabled,
        hpx::program_options::options_description& options,
        std::set<std::string>& startup_handled)
    {
        try
        {
            // initialize the factory instance using the preferences from the
            // ini files
            util::section const* glob_ini = nullptr;
            if (ini.has_section("settings"))
                glob_ini = ini.get_section("settings");

            util::section const* plugin_ini = nullptr;
            std::string const plugin_section("hpx.plugins." + instance);
            if (ini.has_section(plugin_section))
                plugin_ini = ini.get_section(plugin_section);

            error_code ec(throwmode::lightweight);
            if (nullptr == plugin_ini ||
                "0" == plugin_ini->get_entry("no_factory", "0"))
            {
                // get the factory
                hpx::util::plugin::plugin_factory<
                    plugins::plugin_factory_base> const pf(d, "factory");

                // create the component factory object, if not disabled
                std::shared_ptr<plugins::plugin_factory_base> const f(
                    pf.create(instance, ec, glob_ini, plugin_ini, isenabled));
                if (!ec)
                {
                    // store component factory and module for later use
                    plugin_factory_type data(f, isenabled);
                    std::pair<plugin_map_type::iterator, bool> const p =
                        plugins_.insert(
                            plugin_map_type::value_type(instance, data));

                    if (!p.second)
                    {
                        LRT_(fatal).format(
                            "duplicate plugin type: {}", instance);
                        return false;
                    }

                    LRT_(info).format("dynamic loading succeeded: {}: {}",
                        hpx::filesystem::to_string(lib), instance);
                }
                else
                {
                    LRT_(warning).format(
                        "dynamic loading of plugin factory failed: {}: {}: {}",
                        hpx::filesystem::to_string(lib), instance,
                        get_error_what(ec));
                }
            }

            // make sure startup/shutdown registration is called once for each
            // module, same for plugins
            if (!startup_handled.contains(d.get_name()))
            {
                startup_handled.insert(d.get_name());
                load_commandline_options(d, options, ec);
                if (ec)
                    ec = error_code(throwmode::lightweight);
                load_startup_shutdown_functions(d, ec);
            }
        }
        catch (hpx::exception const&)
        {
            throw;
        }
        catch (std::logic_error const& e)
        {
            LRT_(warning).format("dynamic loading failed: {}: {}: {}",
                hpx::filesystem::to_string(lib), instance, e.what());
            return false;
        }
        catch (std::exception const& e)
        {
            LRT_(warning).format("dynamic loading failed: {}: {}: {}",
                hpx::filesystem::to_string(lib), instance, e.what());
            return false;
        }
        return true;
    }

    bool runtime_support::load_plugin_dynamic(util::section& ini,
        std::string const& instance, std::string const& plugin,
        filesystem::path lib, bool const isenabled,
        hpx::program_options::options_description& options,
        std::set<std::string>& startup_handled)
    {
        auto const it = modules_.find(HPX_MANGLE_STRING(plugin));
        if (it != modules_.cend())
        {
            // use loaded module, instantiate the requested factory
            return load_plugin(it->second, ini, instance, plugin, lib,
                isenabled, options, startup_handled);
        }

        // get the handle of the library
        error_code ec(throwmode::lightweight);
        hpx::util::plugin::dll d(
            hpx::filesystem::to_string(lib), HPX_MANGLE_STRING(plugin));
        d.load_library(ec);
        if (ec)
        {
            // build path to component to load
            std::string const libname(HPX_MAKE_DLL_STRING(plugin));
            lib /= filesystem::path(libname);
            d.load_library(ec);
            if (ec)
            {
                LRT_(warning).format("dynamic loading failed: {}: {}: {}",
                    hpx::filesystem::to_string(lib), instance,
                    get_error_what(ec));
                return false;    // next please :-P
            }
        }

        // now, instantiate the requested factory
        if (!load_plugin(d, ini, instance, plugin, lib, isenabled, options,
                startup_handled))
        {
            return false;    // next please :-P
        }

        modules_.emplace(HPX_MANGLE_STRING(plugin), d);
        return true;    // plugin got loaded
    }
#endif
}    // namespace hpx::components::server
