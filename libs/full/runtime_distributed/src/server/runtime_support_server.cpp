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
#include <hpx/modules/agas_base.hpp>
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
#include <hpx/modules/threading_base.hpp>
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
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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
    hpx::components::server::runtime_support::abort_suspended_threads_action,
    abort_suspended_threads_action,
    hpx::actions::abort_suspended_threads_action_id)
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
HPX_REGISTER_ACTION_ID(hpx::components::server::runtime_support::
                           finish_calls_to_leaving_locality_action,
    finish_calls_to_leaving_locality_action,
    hpx::actions::finish_calls_to_leaving_locality_action_id)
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
    // shutdown(). The time is given in seconds, a negative one stands for the
    // default.
    // Not used in builds without networking.
    [[maybe_unused]] static std::chrono::steady_clock::duration
    to_notify_timeout(double const seconds)
    {
        if (seconds < 0.0)
        {
            return std::chrono::seconds(5);
        }

        // Not a limit for the caller: keeps now() + timeout from overflowing for
        // times like duration::max(), which mean "without a limit"
        constexpr double year = 365. * 24 * 3600;
        return std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>((std::min) (seconds, year)));
    }

    // function to be called during shutdown
    // Action: shut down this runtime system instance
    void runtime_support::shutdown(double const timeout,
        hpx::id_type const& respond_to, bool const force_disconnect,
        [[maybe_unused]] double const notify_timeout)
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
            // to stop for notify_timeout only (see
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
            timer = hpx::async([done = functions_done.get_future(),
                                   limit = to_notify_timeout(notify_timeout)] {
                if (done.wait_for(limit) == hpx::future_status::timeout)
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
        bool const acknowledged = force_disconnect && respond_to;
        if (acknowledged)
        {
            hpx::trigger_lco_event(respond_to, false);
        }

        // After an error, threads may wait for the failed locality: abort
        // them instead of waiting for them in stop() (see
        // shutdown_all_after_error()). A removed locality first completes
        // its calls still waiting for a reply, as stop() does: a thread
        // checking one would keep the wait busy otherwise.
        if (application_failed())
        {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            if (force_disconnect)
            {
                parcelset::detail::abandon_all_outstanding_calls();
            }
#endif
            abort_suspended_threads_and_wait(timeout);
        }

        // initiate system shutdown
        stop(timeout, acknowledged ? hpx::invalid_id : respond_to, false,
            force_disconnect);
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

    // Wait for all futures and log errors instead of propagating them. Used
    // while shutting down: a locality that failed to disconnect or can't be
    // reached must not keep the other localities from being shut down.
    void wait_all_log_shutdown_failures(
        std::vector<hpx::future<void>>& results, char const* function)
    {
        if (!hpx::wait_all_nothrow(results))
        {
            return;
        }

        for (auto& result : results)
        {
            if (!result.has_exception())
            {
                continue;
            }

            try
            {
                result.get();
            }
            catch (hpx::exception const& e)
            {
                if (!hpx::parcelset::is_locality_lost_error(e))
                {
                    LRT_(warning).format(
                        "{}: ignoring the failure of a locality to shut "
                        "down: {}",
                        function, hpx::get_error_what(e));
                }
            }
            catch (std::exception const& e)
            {
                LRT_(warning).format(
                    "{}: ignoring the failure of a locality to shut down: {}",
                    function, e.what());
            }
            catch (...)
            {
                LRT_(warning).format(
                    "{}: ignoring an unknown failure of a locality to shut "
                    "down",
                    function);
            }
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

#if defined(HPX_HAVE_NETWORKING)
namespace {

    // How long a locality waits for its own threads to finish before it
    // hands the termination detection token on, see
    // runtime_support::send_dijkstra_termination_token(). A locality that
    // is still busy by then passes a black token on.
    constexpr std::chrono::milliseconds dijkstra_passivity_check(10);

    // The time limit a termination detection round starts with for handing
    // a token to another locality, see
    // runtime_support::send_dijkstra_termination_token(). The limit grows
    // from there while sends keep timing out, see
    // detail::dijkstra_extended_send_timeout().
    //
    // hpx.termination_detection.send_timeout (in milliseconds) sets the
    // starting value explicitly. The entry exists in every configuration,
    // but its default is empty (as for other optional entries, e.g. the
    // polling pools), so an empty value means it is not set: the starting
    // value is then derived from hpx.agas.rpc_timeout (see
    // detail::dijkstra_initial_send_timeout()).
    std::chrono::milliseconds dijkstra_start_send_timeout()
    {
        std::string const value = hpx::get_config_entry(
            "hpx.termination_detection.send_timeout", std::string());
        if (value.empty())
        {
            return hpx::components::server::detail::
                dijkstra_initial_send_timeout(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        hpx::agas::get_rpc_timeout().value()));
        }

        // Parse the entry as a signed number: an unsigned parse would take
        // "-1" for 2^64 - 1, which turns into a negative duration, and a wait
        // for a negative duration returns at once, i.e. every send would be
        // given up. A value that doesn't parse at all yields 0, and is
        // rejected along with the values out of range.
        std::int64_t const timeout =
            hpx::util::from_string<std::int64_t>(value, std::int64_t(0));

        if (!hpx::components::server::detail::dijkstra_valid_send_timeout(
                timeout))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "dijkstra_start_send_timeout",
                "invalid value \"{}\" of "
                "hpx.termination_detection.send_timeout, expected a number "
                "of milliseconds from {} to {}",
                value,
                hpx::components::server::detail::dijkstra_min_send_timeout_ms,
                hpx::components::server::detail::dijkstra_max_send_timeout_ms);
        }
        return std::chrono::milliseconds(timeout);
    }

    // The value the token send limit stops growing at:
    // hpx.agas.rpc_timeout, within the accepted range of send limits. A
    // starting value above it is used as it is, see
    // detail::dijkstra_extended_send_timeout().
    std::chrono::milliseconds dijkstra_send_timeout_cap()
    {
        return hpx::components::server::detail::dijkstra_clamp_send_timeout(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                hpx::agas::get_rpc_timeout().value()));
    }

    // Whether the given locality is known to be gone: it was disconnected
    // (hpx::force_disconnect, or a disconnect the parcel layer recorded), or
    // it is no longer registered with AGAS. The parcel layer reports the
    // errors of a connection whose peer went away as locality_was_disconnected
    // also for a peer that is still alive (a reset connection, for instance),
    // so that error alone doesn't tell that the locality is gone; this is the
    // check the parcel layer itself makes before it takes a failed send for a
    // lost destination (see parcelhandler.cpp).
    //
    // An error of the AGAS lookup other than an unknown locality proves
    // nothing, the locality isn't taken for gone then.
    bool destination_confirmed_gone(std::uint32_t const locality_id)
    {
        if (hpx::parcelset::locality_was_disconnected(locality_id))
        {
            return true;
        }

        hpx::error_code ec(hpx::throwmode::lightweight);
        // null if the locality couldn't be resolved
        auto const endpoints = hpx::naming::get_agas_client().resolve_locality(
            hpx::naming::get_gid_from_locality_id(locality_id), ec);
        if (ec)
        {
            return hpx::parcelset::is_locality_lost_error(ec) ||
                ec.value() == static_cast<int>(hpx::error::bad_parameter);
        }
        return !endpoints || endpoints->empty();
    }

#if defined(HPX_HAVE_FORCE_DISCONNECT)
    // Finds out whether the given locality is lost: sends it a token of probe 0,
    // which no locality hands on (see dijkstra_termination()). The future
    // becomes ready once the send has completed or failed, with whether it
    // failed because the locality is lost.
    hpx::future<bool> refuses_parcels(
        std::uint32_t const locality_id, std::uint32_t const here)
    {
        struct answer
        {
            hpx::promise<bool> lost;
            std::atomic<bool> given = false;

            void give(bool const is_lost)
            {
                // The flag guards only itself, the promise hands over the
                // answer, hence relaxed.
                if (!given.exchange(true, std::memory_order_relaxed))
                {
                    lost.set_value(is_lost);
                }
            }
        };

        auto state = std::make_shared<answer>();
        hpx::future<bool> result = state->lost.get_future();

        // post_cb may connect to the locality, which can take long: call it on
        // a thread of its own
        hpx::post([state = HPX_MOVE(state), locality_id, here] {
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    using action_type = hpx::components::server::
                        runtime_support::dijkstra_termination_action;

                    hpx::id_type const id =
                        hpx::naming::get_id_from_locality_id(locality_id);
                    hpx::post_cb<action_type>(
                        id,
                        [state](std::error_code const& ec,
                            hpx::parcelset::parcel const&) {
                            state->give(
                                hpx::parcelset::is_locality_lost_error(ec));
                        },
                        here, std::uint64_t(0), std::vector<std::uint32_t>(),
                        std::vector<std::uint64_t>(), std::int64_t(1), false,
                        false);
                },
                [&](std::exception_ptr const& e) {
                    state->give(hpx::parcelset::is_locality_lost_error(e));
                });
        });
        return result;
    }
#endif
}    // namespace
#endif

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

    void runtime_support::check_termination_detection_settings()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
        // Throws bad_parameter for an invalid value, see
        // dijkstra_start_send_timeout().
        [[maybe_unused]] auto const timeout = dijkstra_start_send_timeout();
#endif
    }

    // initiate system shutdown for all localities
    static void invoke_shutdown_functions(
        [[maybe_unused]] std::vector<hpx::id_type> const& localities,
        [[maybe_unused]] bool pre_shutdown,
        [[maybe_unused]] std::uint32_t after_error_requested_by =
            naming::invalid_locality_id)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        std::vector<hpx::future<void>> results;
        results.reserve(localities.size());

        for (auto const& l : localities)
        {
            using call_shutdown_functions_action = hpx::components::server::
                runtime_support::call_shutdown_functions_action;
            try
            {
                results.push_back(hpx::async(call_shutdown_functions_action(),
                    l, pre_shutdown, after_error_requested_by));
            }
            catch (hpx::exception const& e)
            {
                if (!hpx::parcelset::is_locality_lost_error(e))
                {
                    LRT_(warning).format(
                        "invoke_shutdown_functions: ignoring the failure to "
                        "reach locality {}: {}",
                        naming::get_locality_id_from_id(l),
                        hpx::get_error_what(e));
                }
            }
            catch (std::exception const& e)
            {
                LRT_(warning).format(
                    "invoke_shutdown_functions: ignoring the failure to reach "
                    "locality {}: {}",
                    naming::get_locality_id_from_id(l), e.what());
            }
            catch (...)
            {
                LRT_(warning).format(
                    "invoke_shutdown_functions: ignoring an unknown failure "
                    "to reach locality {}",
                    naming::get_locality_id_from_id(l));
            }
        }

        wait_all_log_shutdown_failures(results, "invoke_shutdown_functions");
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

    detail::dijkstra_send_result
    runtime_support::send_dijkstra_termination_token(
        [[maybe_unused]] std::uint32_t const target_locality_id,
        [[maybe_unused]] std::uint32_t initiating_locality_id,
        [[maybe_unused]] std::uint64_t const probe,
        [[maybe_unused]] std::vector<std::uint32_t> const& ring,
        std::vector<std::uint64_t> observations,
        [[maybe_unused]] std::chrono::milliseconds const send_timeout,
        [[maybe_unused]] bool dijkstra_token,
        [[maybe_unused]] bool send_timed_out)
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
        bool const passive = tm.wait_for(dijkstra_passivity_check);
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
        bool was_black;
        if (get_locality_id() == initiating_locality_id)
        {
            was_black = dijkstra_color_.exchange(false);
        }
        else
        {
            auto const it = std::ranges::find(ring, get_locality_id());
            HPX_ASSERT(it != ring.end() && observations.size() == ring.size());
            if (it == ring.end() || observations.size() != ring.size())
            {
                // An inconsistent snapshot cannot establish quiescence.
                was_black = true;
            }
            else
            {
                auto const index = static_cast<std::size_t>(it - ring.begin());
                std::lock_guard l(dijkstra_mtx_);
                was_black = dijkstra_worker_activity_.observe(
                    dijkstra_color_.exchange(false), observations[index]);
            }
        }
        if (!passive || was_black)
            dijkstra_token = true;

        // Take the reason for the color along with it: if this locality is
        // black because one of its token sends timed out, the token reports
        // that, so that the initiator grows the send limit for its next
        // probe (see dijkstra_send_timed_out_). Like the color, the report
        // is restored if the send fails.
        //
        // The flag is taken after the color. A timed-out send sets the flag
        // before it makes this locality black, with a release store of the
        // color (see send_failed below), which the exchange of the color
        // above synchronizes with if it read that black. So a color made
        // black by a timed-out send is never taken without its reason. The
        // flag publishes no other data, relaxed is enough for it otherwise.
        bool const was_timed_out =
            dijkstra_send_timed_out_.exchange(false, std::memory_order_relaxed);
        if (was_timed_out)
        {
            send_timed_out = true;
        }

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        // The time limit for the send, see below: the limit the initiator
        // chose for this probe (see detail::dijkstra_extended_send_timeout()).
        std::chrono::milliseconds const timeout = send_timeout;

        // Restores the color this locality had before the token was handed
        // over, so that a retry (to another locality) carries the taint. A
        // send that failed for any reason other than the destination being
        // gone (disconnected, or left AGAS), or that timed out, makes this
        // locality black, so that the token it hands on next is black, and
        // with it the probe: the destination may be alive and busy, and must
        // not be skipped by a successful probe (see
        // detail::dijkstra_color_after_failed_send()).
        //
        // Only the color itself is published through this store, it carries
        // no other data, and the next read of it is the exchange above, in
        // the retry on this thread, or the read of the initiator after the
        // probe is over, which the token or the end of the probe orders after
        // this store. Single-variable coherence is all that is needed, hence
        // relaxed. A concurrent dijkstra_make_black() can only make it black
        // as well.
        //
        // A send that timed out (\p timed_out), or a locality that was black
        // because of an earlier timed-out send, also records that as the
        // reason for the color (see dijkstra_send_timed_out_). The flag is
        // set before the color, and the color is stored with release
        // semantics then, so that the exchange of the color above, in the
        // next send, which reads that black, also reads the flag.
        auto const send_failed = [&](bool const destination_gone,
                                     bool const timed_out = false) {
            if (detail::dijkstra_color_after_failed_send(
                    was_black, destination_gone))
            {
                if (timed_out || was_timed_out)
                {
                    dijkstra_send_timed_out_.store(
                        true, std::memory_order_relaxed);
                    dijkstra_color_.store(true, std::memory_order_release);
                }
                else
                {
                    dijkstra_color_.store(true, std::memory_order_relaxed);
                }
            }
            return destination_gone ?
                detail::dijkstra_send_result::destination_gone :
                detail::dijkstra_send_result::failed;
        };

        // The outcome of the send is handed over through a promise: the
        // post_cb completion callback fulfills it with the error code of the
        // send, or the thread that calls post_cb (see below) with the
        // exception post_cb threw. Whichever comes first wins (only one of
        // them should ever happen, the flag makes sure the promise is never
        // fulfilled twice). The state is owned by the callback and by that
        // thread as well, as both may run after this function returned: a
        // send that doesn't complete within the time limit is given up
        // below, without waiting for them.
        //
        // The state would be moved into the callback's capture, if it could:
        // post_cb stores the callback as parcelset::write_handler_type, an
        // hpx::function, which requires a copyable callable, and hpx::promise
        // (like std::unique_ptr) is move-only. Hence the shared ownership,
        // until write_handler_type can hold move-only callables.
        struct send_state
        {
            hpx::promise<std::error_code> done;
            std::atomic<bool> completed = false;

            // Claims the right to fulfill the promise. The flag guards only
            // itself, the outcome is handed over (and synchronized) by the
            // promise, hence relaxed.
            bool claim() noexcept
            {
                return !completed.exchange(true, std::memory_order_relaxed);
            }
        };

        auto state = std::make_shared<send_state>();
        hpx::future<std::error_code> outcome = state->done.get_future();

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                // post_cb is called on a thread of its own, so that the time
                // limit below covers all of the send. A parcelport may do
                // more than queue the parcel before post_cb returns: TCP
                // sets up a connection to a locality it hasn't talked to yet
                // on the calling thread, which can block for long if the
                // destination doesn't answer. The thread gets copies of
                // everything it needs, it may outlive this function.
                //
                // With a single worker thread, the wait below can only end
                // once that thread is free again: a blocking connect attempt
                // of TCP keeps it until the attempt returns (between its
                // attempts, TCP suspends the thread). The limit may be
                // exceeded by one attempt then; the send counts as timed
                // out, and the initiator grows the limit for the next probe
                // (see detail::dijkstra_extended_send_timeout()). Making the
                // connection setup of TCP asynchronous removes this.
                hpx::post(
                    [state, target_locality_id, initiating_locality_id, probe,
                        ring, observations = HPX_MOVE(observations), timeout,
                        dijkstra_token, send_timed_out]() mutable {
                        hpx::detail::try_catch_exception_ptr(
                            [&]() {
                                hpx::id_type const id(
                                    naming::get_id_from_locality_id(
                                        target_locality_id));

                                hpx::post_cb<dijkstra_termination_action>(
                                    id,
                                    [state](std::error_code const& e,
                                        parcelset::parcel const&) {
                                        if (state->claim())
                                        {
                                            state->done.set_value(e);
                                        }
                                    },
                                    initiating_locality_id, probe, ring,
                                    HPX_MOVE(observations),
                                    static_cast<std::int64_t>(timeout.count()),
                                    dijkstra_token, send_timed_out);
                            },
                            [&](std::exception_ptr const& e) {
                                // post_cb threw, i.e. the completion callback
                                // above was never registered and will never
                                // run. The exception is classified by the
                                // waiting thread, see below.
                                if (state->claim())
                                {
                                    state->done.set_exception(e);
                                }
                            });
                    });

                // Not every parcelport reports a failed send through the
                // completion callback (only TCP does, so far), and one that
                // never gets a reply from a lost peer may not run it in any
                // useful time, so the wait is bounded. A send that doesn't
                // complete in time counts as failed, and makes the probe
                // unsuccessful (see send_failed above): the destination may
                // only be slow, and the next probe asks it again. Its token
                // may still be delivered later, the receiving localities and
                // the initiator drop such a duplicate (see
                // dijkstra_termination()).
                if (outcome.wait_for(timeout) != hpx::future_status::ready)
                {
                    LRT_(warning).format(
                        "runtime_support::send_dijkstra_termination_token: "
                        "sending the token of probe {} to locality {} did not "
                        "complete within {} ms, trying the next locality "
                        "(the probe is unsuccessful)",
                        probe, target_locality_id, timeout.count());
                    send_failed(false, true);
                    return detail::dijkstra_send_result::timed_out;
                }

                // rethrows the exception post_cb threw, if any, see the
                // handler below
                if (std::error_code const ec = outcome.get(); ec)
                {
                    // The parcel layer reports a destination that went away
                    // (including the errors of a connection whose peer went
                    // away) as locality_was_disconnected. Any other error
                    // proves nothing about the destination, and neither does
                    // this one alone: a connection to a live locality may
                    // have been reset. The destination is skipped with the
                    // color kept only if it is known to be gone (see
                    // destination_confirmed_gone()), otherwise the probe is
                    // unsuccessful. A locality that is gone but still
                    // registered with AGAS makes probes unsuccessful until
                    // AGAS has removed it, as a timed-out send does.
                    bool const destination_gone =
                        detail::dijkstra_destination_gone(ec, [&] {
                            return destination_confirmed_gone(
                                target_locality_id);
                        });
                    LRT_(warning).format(
                        "runtime_support::send_dijkstra_termination_token: "
                        "sending the token of probe {} to locality {} "
                        "failed: {}{}",
                        probe, target_locality_id, ec.message(),
                        destination_gone ? "" : " (the probe is unsuccessful)");
                    return send_failed(destination_gone);
                }
                return detail::dijkstra_send_result::sent;
            },
            [&](std::exception_ptr const& e) {
                // post_cb threw, i.e. the completion callback above was never
                // registered and will never run.
                //
                // A locality that went away fails either as disconnected, or,
                // if it is gone from AGAS already (it was in the ring the
                // initiator built, but left since), as an unknown locality.
                // Both mean the token can't be handed to it, the next
                // locality in the ring is tried. Anything else is unexpected
                // and is rethrown, the color is restored (and made black, as
                // nothing is known about the destination) beforehand.
                if (!hpx::parcelset::is_locality_lost_error(e) &&
                    hpx::get_error(e) != hpx::error::bad_parameter)
                {
                    send_failed(false);
                    std::rethrow_exception(e);
                }

                // An unknown locality has left AGAS. A disconnected one is
                // confirmed to be gone first, as above: otherwise the probe
                // is unsuccessful.
                bool const destination_gone =
                    hpx::get_error(e) == hpx::error::bad_parameter ||
                    destination_confirmed_gone(target_locality_id);
                LRT_(warning).format(
                    "runtime_support::send_dijkstra_termination_token: "
                    "could not send the token of probe {} to locality {}: "
                    "{}{}",
                    probe, target_locality_id, hpx::get_error_what(e),
                    destination_gone ? "" : " (the probe is unsuccessful)");
                return send_failed(destination_gone);
            });
#else
        HPX_ASSERT(false);
        return detail::dijkstra_send_result::failed;
#endif
    }

    // invoked during termination detection
    void runtime_support::dijkstra_termination(
        std::uint32_t const initiating_locality_id, std::uint64_t const probe,
        std::vector<std::uint32_t> const& ring,
        std::vector<std::uint64_t> observations,
        std::int64_t const send_timeout_ms, bool const dijkstra_token,
        bool const send_timed_out)
    {
        applier::applier& appl = hpx::applier::get_applier();
        agas::addressing_service& agas_client = naming::get_agas_client();

        agas_client.start_shutdown();

        // The first token to arrive is how this locality learns that the
        // application is shutting down.
        notify_supervision_of_shutdown();

        parcelset::parcelhandler const& ph = appl.get_parcel_handler();
        ph.flush_parcels();

        std::uint32_t const locality_id = get_locality_id();

        if (initiating_locality_id == locality_id)
        {
            // We received the token after a full circle. The lock guards the
            // number of the awaited probe together with the promise the
            // initiator waits on (dijkstra_token_arrived_), which it replaces
            // for every probe.
            std::unique_lock<dijkstra_mtx_type> const l(dijkstra_mtx_);
            [[maybe_unused]] hpx::util::ignore_while_checking<
                std::unique_lock<dijkstra_mtx_type>> il(&l);

            // Only the first token of the awaited probe counts. A duplicate
            // (a send that timed out was delivered after all, and was sent
            // again), a token of an earlier probe, or a token the initiator
            // gave up waiting for would fulfill the promise of the current
            // probe a second time, or report the color of a probe that is
            // over.
            if (probe != dijkstra_awaited_probe_)
            {
                LRT_(info).format(
                    "runtime_support::dijkstra_termination: dropping the "
                    "token of probe {}, awaiting probe {}",
                    probe, dijkstra_awaited_probe_);
                return;
            }
            dijkstra_awaited_probe_ = 0;
            dijkstra_confirmed_activity_ = HPX_MOVE(observations);

            // The color is stored before the promise is fulfilled, and the
            // initiator reads it only after its wait for the promise
            // returned, which orders the two. Relaxed is enough.
            if (dijkstra_token)
            {
                // unsuccessful termination
                dijkstra_color_.store(true, std::memory_order_relaxed);
            }

            // The token passed a locality that was black because one of its
            // token sends had timed out (see dijkstra_send_timed_out_): the
            // initiator grows the send limit for its next probe. Stored
            // before the promise is fulfilled, like the color, and read by
            // the initiator after its wait returned, which orders the two.
            if (send_timed_out)
            {
                dijkstra_send_timed_out_.store(true, std::memory_order_relaxed);
            }
            dijkstra_token_arrived_.set_value();
            return;
        }

        // Forward each probe's token only once. A token whose probe number is
        // not higher than the last one forwarded is a duplicate (a send to
        // this locality that timed out was delivered after all, and the
        // sender handed the token on to another locality as well), or the
        // token of an earlier probe. Forwarding it would put a second token
        // of the same probe into the ring, or a token the initiator no longer
        // waits for. No data is published through this counter, it only has
        // to be updated atomically, hence relaxed.
        std::uint64_t forwarded =
            dijkstra_forwarded_probe_.load(std::memory_order_relaxed);
        do
        {
            if (probe <= forwarded)
            {
                LRT_(info).format(
                    "runtime_support::dijkstra_termination: dropping the "
                    "token of probe {}, already forwarded probe {}",
                    probe, forwarded);
                return;
            }
        } while (!dijkstra_forwarded_probe_.compare_exchange_weak(
            forwarded, probe, std::memory_order_relaxed));

        // The time limit for the sends of this probe, chosen by the initiator
        // (see detail::dijkstra_extended_send_timeout()). It is kept within
        // the accepted range, in case a token carries a value outside it.
        std::chrono::milliseconds const send_timeout =
            detail::dijkstra_clamp_send_timeout(
                std::chrono::milliseconds(send_timeout_ms));

        // accommodate for disconnected localities: try the localities after
        // this one in the ring the initiator built for this probe, ending
        // with the initiator
        bool const token_sent = detail::dijkstra_forward_token(ring,
            locality_id, initiating_locality_id,
            [&](std::uint32_t const target_locality_id) {
                return send_dijkstra_termination_token(target_locality_id,
                           initiating_locality_id, probe, ring, observations,
                           send_timeout, dijkstra_token, send_timed_out) ==
                    detail::dijkstra_send_result::sent;
            }).has_value();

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
                        initiating_locality_id, probe, ring, observations,
                        send_timeout, dijkstra_token,
                        send_timed_out) == detail::dijkstra_send_result::sent;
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

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_FORCE_DISCONNECT) &&      \
    !defined(HPX_COMPUTE_DEVICE_CODE)
    void runtime_support::remove_lost_localities(
        std::vector<std::uint32_t> const& ring,
        std::vector<std::uint32_t>& suspects,
        std::chrono::milliseconds const timeout)
    {
        agas::addressing_service const& agas_client = naming::get_agas_client();
        std::uint32_t const here = get_locality_id();

        // Only localities that connected late can be removed, see
        // remove_locality()
        std::vector<std::uint32_t> refused;
        std::ranges::copy_if(
            ring, std::back_inserter(refused), [&](std::uint32_t const id) {
                return id != here &&
                    agas_client.is_connecting(
                        naming::get_gid_from_locality_id(id));
            });

        // Ask all of them at the same time, and keep those that are lost
        std::vector<hpx::future<bool>> answers;
        answers.reserve(refused.size());
        std::ranges::transform(refused, std::back_inserter(answers),
            [&](std::uint32_t const id) { return refuses_parcels(id, here); });

        auto const deadline = std::chrono::steady_clock::now() + timeout;
        auto answer = answers.begin();
        std::erase_if(refused, [&](std::uint32_t) {
            hpx::future<bool>& lost = *answer++;
            return lost.wait_until(deadline) != hpx::future_status::ready ||
                !lost.get();
        });

        // One failed send proves nothing (see destination_confirmed_gone()),
        // so a locality is removed only if it has refused the previous time
        // as well.
        auto const again =
            std::ranges::partition(refused, [&](std::uint32_t const id) {
                return std::ranges::find(suspects, id) == suspects.end();
            });
        for (std::uint32_t const id : again)
        {
            LRT_(warning).format(
                "runtime_support::remove_lost_localities: locality {} was "
                "lost while the application shuts down, removing it.",
                id);

            // It can't answer, so don't wait for it. If the removal fails, the
            // locality is asked again.
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    remove_locality(
                        naming::get_id_from_locality_id(id), 0.0, ec);
                },
                [&](std::exception_ptr const& e) {
                    LRT_(error).format(
                        "runtime_support::remove_lost_localities: could not "
                        "remove locality {}: {}",
                        id, hpx::get_error_what(e));
                });
        }
        suspects = HPX_MOVE(refused);
    }
#endif

    // Kick off termination detection, this is modeled after Dijkstra's paper:
    // http://www.cs.mcgill.ca/~lli22/575/termination3.pdf.
    std::size_t runtime_support::dijkstra_termination_detection()
    {
#if defined(HPX_HAVE_NETWORKING)
        // The token travels a ring made of the ids of the localities that
        // exist when a probe starts, highest first (see
        // detail::dijkstra_make_ring()). Those ids are not contiguous once a
        // locality has gone away (e.g. after hpx::force_disconnect()), and a
        // locality connecting later gets a higher id than all others, so the
        // ring is made of the ids themselves. Localities may come and go
        // while termination detection runs (also between its two rounds in
        // shutdown_all(), while the shutdown functions run), so the ring is
        // built anew for every probe: a probe then neither waits for a
        // locality that is gone, nor misses one that connected since. The
        // ring is sent along with the token, so every locality forwards it
        // over the same ring.
        auto const current_ring = [] {
            std::vector<hpx::id_type> const locality_ids =
                find_all_localities();

            std::vector<std::uint32_t> ids;
            ids.reserve(locality_ids.size());
            for (hpx::id_type const& id : locality_ids)
            {
                ids.push_back(naming::get_locality_id_from_id(id));
            }
            return detail::dijkstra_make_ring(HPX_MOVE(ids));
        };

        if (current_ring().size() == 1)
#endif

        {
            // While no real distributed termination detection has to be
            // performed, we should still wait for the thread-queues to drain.
            applier::applier& appl = hpx::applier::get_applier();
            threads::threadmanager const& tm = appl.get_thread_manager();

            // Stop waiting once the application has failed, as the probes
            // below do (see shutdown_all_after_error()).
            struct application_failed_token
            {
                runtime_support& self;

                [[nodiscard]] bool stop_requested() const
                {
                    return self.application_failed();
                }
            };

            // a zero duration means no time limit
            [[maybe_unused]] bool const idle =
                tm.wait_for(application_failed_token{*this},
                    hpx::chrono::steady_duration(
                        std::chrono::steady_clock::duration::zero()));
            [[maybe_unused]] auto const result = tm.cleanup_terminated(true);

            return 0;
        }

#if defined(HPX_HAVE_NETWORKING)
        std::uint32_t const initiating_locality_id = get_locality_id();

        std::size_t count = 0;    // keep track of number of trials

        // A probe that could not be handed to any other locality, because
        // every other locality is confirmed gone (disconnected, or left
        // AGAS), will not be delivered by repeating it, the ring is simply
        // missing those localities. Bound those retries the way
        // dijkstra_termination already bounds its own fallback, so a busy
        // initiator that is left alone ends shutdown with a diagnostic
        // instead of probing until the job hits its wall clock. A probe that
        // is delivered and returns black is an ordinary unsuccessful probe
        // under rule 3 and stays unbounded, and so does a probe that skipped
        // a locality that is still registered (the send to it failed for
        // another reason, or timed out): that locality may still be busy,
        // see detail::dijkstra_count_undeliverable_probe().
        constexpr std::size_t max_undeliverable_probes = 3;
        std::size_t undeliverable_probes = 0;

        // The number of probes in a row whose tokens didn't come back in
        // time, see detail::dijkstra_extended_return_timeout().
        std::size_t expired_returns = 0;

        // The time limit for handing the token to another locality: it
        // starts at start_send_timeout, and doubles after every probe in
        // which a token send timed out, up to max_send_timeout, see
        // detail::dijkstra_extended_send_timeout() and
        // detail::dijkstra_count_send_timeouts(). The settings are read
        // once for the whole round (they were checked when the runtime
        // started, see check_termination_detection_settings()).
        std::chrono::milliseconds const start_send_timeout =
            dijkstra_start_send_timeout();
        std::chrono::milliseconds const max_send_timeout =
            dijkstra_send_timeout_cap();

        // The probes with a timed-out token send, see
        // detail::dijkstra_count_send_timeouts().
        detail::dijkstra_send_timeout_count send_timeouts;
        bool reprobe = false;

#if defined(HPX_HAVE_FORCE_DISCONNECT) && !defined(HPX_COMPUTE_DEVICE_CODE)
        // The localities that refused parcels when they were last asked, and
        // when that was, see remove_lost_localities()
        std::vector<std::uint32_t> suspects;
        auto last_asked = std::chrono::steady_clock::now();
#endif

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

                // The reason for a black color goes along with the color (see
                // dijkstra_send_timed_out_), so it is cleared with it. The
                // flag publishes no other data, hence relaxed.
                dijkstra_send_timed_out_.store(
                    false, std::memory_order_relaxed);

                // the time limit for the token sends of this probe, see above
                std::chrono::milliseconds const send_timeout =
                    detail::dijkstra_extended_send_timeout(start_send_timeout,
                        max_send_timeout, send_timeouts.timed_out_probes);

                // the localities this probe asks, see above
                std::vector<std::uint32_t> const ring = current_ring();

                // Every probe gets a new number, so that the localities can
                // tell its token from duplicates and from the tokens of
                // earlier probes (see dijkstra_termination()).
                std::uint64_t const probe = ++dijkstra_last_initiated_probe_;

                // Fulfilled by the token of this probe once it comes back
                // (see dijkstra_termination()). A fresh promise for every
                // probe: the one of the previous probe may have been given
                // up on, see below.
                //
                // The promise of the previous probe is released only after
                // the lock: if that probe was given up on, its promise was
                // never fulfilled, and releasing it abandons its shared
                // state, which stores a broken_promise error. Creating that
                // error may suspend this thread (it collects the exception's
                // information), which must not happen while the spinlock is
                // held. Declared before the lock, so it is destroyed after it.
                hpx::promise<void> previous_token_arrived;
                std::vector<std::uint64_t> observations;
                hpx::future<void> token_arrived;
                {
                    std::unique_lock<dijkstra_mtx_type> const l(dijkstra_mtx_);
                    previous_token_arrived = HPX_MOVE(dijkstra_token_arrived_);
                    // Never compare generations belonging to different
                    // workers, even if the changed ring has the same size.
                    if (ring != dijkstra_confirmed_ring_)
                    {
                        dijkstra_confirmed_activity_.assign(ring.size(), 0);
                        dijkstra_confirmed_ring_ = ring;
                    }
                    observations = dijkstra_confirmed_activity_;
                    dijkstra_token_arrived_ = hpx::promise<void>();
                    token_arrived = dijkstra_token_arrived_.get_future();
                    dijkstra_awaited_probe_ = probe;
                }

                {
                    // Walk the ring from the initiator's own entry, so the
                    // walk starts at its successor and ends at the initiator.
                    // The last hop of the walk and the fallback below both
                    // hand the token back to this locality. Those sends are
                    // local and therefore always succeed, so a probe that
                    // reached nobody still reports a successful handoff.
                    // Count undeliverable probes off whether some other
                    // locality accepted the token instead.
                    //
                    // A probe that skipped a locality whose send failed for
                    // any reason other than the locality being gone (or
                    // timed out) does not count as undeliverable: that
                    // locality is still registered and may be busy, so
                    // giving up on it could let shutdown proceed while it
                    // still has work (see
                    // detail::dijkstra_count_undeliverable_probe()).
                    //
                    // A send that timed out is remembered as well: the send
                    // limit grows for the next probe then (see
                    // detail::dijkstra_extended_send_timeout()).
                    bool skipped_live_locality = false;
                    bool own_send_timed_out = false;
                    auto const send_token =
                        [&](std::uint32_t const target_locality_id) {
                            auto const sent = send_dijkstra_termination_token(
                                target_locality_id, initiating_locality_id,
                                probe, ring, observations, send_timeout,
                                dijkstra_color_, false);
                            if (sent == detail::dijkstra_send_result::failed ||
                                sent == detail::dijkstra_send_result::timed_out)
                            {
                                skipped_live_locality = true;
                            }
                            if (sent == detail::dijkstra_send_result::timed_out)
                            {
                                own_send_timed_out = true;
                            }
                            return sent == detail::dijkstra_send_result::sent;
                        };

                    std::optional<std::uint32_t> target =
                        detail::dijkstra_forward_token(ring,
                            initiating_locality_id, initiating_locality_id,
                            send_token);

                    if (!target && send_token(initiating_locality_id))
                    {
                        target = initiating_locality_id;
                    }

                    bool const token_sent = target.has_value();
                    bool const reached_other_locality =
                        token_sent && *target != initiating_locality_id;

                    undeliverable_probes =
                        detail::dijkstra_count_undeliverable_probe(
                            undeliverable_probes, reached_other_locality,
                            skipped_live_locality);

                    // Wait for the token to come back to us, for a limited
                    // time only. A locality that received the token may fail
                    // before it hands it on, and nothing else would end the
                    // wait then. The other localities forward the token
                    // promptly, so a probe that could succeed comes back
                    // within the limit (see detail::dijkstra_return_timeout()).
                    bool token_returned = false;
                    if (token_sent)
                    {
                        std::chrono::milliseconds const return_timeout =
                            detail::dijkstra_extended_return_timeout(
                                detail::dijkstra_return_timeout(ring.size(),
                                    send_timeout, dijkstra_passivity_check),
                                expired_returns);

                        LRT_(info).format(
                            "runtime_support::dijkstra_termination_detection: "
                            "wait for token to come back to us (at most {} "
                            "ms, send limit {} ms).",
                            return_timeout.count(), send_timeout.count());

                        token_returned =
                            token_arrived.wait_for(return_timeout) ==
                            hpx::future_status::ready;
                        if (token_returned)
                        {
                            expired_returns = 0;
                        }
                    }

                    if (!token_returned)
                    {
                        std::unique_lock<dijkstra_mtx_type> const l(
                            dijkstra_mtx_);
                        [[maybe_unused]] hpx::util::ignore_while_checking<
                            std::unique_lock<dijkstra_mtx_type>> il(&l);

                        // The token may have arrived after all, after the
                        // wait timed out, or through a send that was
                        // reported as failed but was delivered nonetheless.
                        // It has then reported its color already, and the
                        // probe counts as returned.
                        if (dijkstra_awaited_probe_ == 0)
                        {
                            token_returned = true;
                        }
                        else
                        {
                            // Wait longer for the token of the next probe.
                            if (token_sent)
                            {
                                ++expired_returns;
                            }

                            // Stop awaiting the probe, so that its token is
                            // dropped if it arrives later, and mark the probe
                            // unsuccessful, so that another one runs. This
                            // thread reads the color below, and it carries
                            // no other data, so relaxed is enough.
                            dijkstra_awaited_probe_ = 0;
                            dijkstra_color_.store(
                                true, std::memory_order_relaxed);

                            if (token_sent)
                            {
                                LRT_(warning).format(
                                    "runtime_support::dijkstra_termination_"
                                    "detection: the token of probe {} did "
                                    "not come back in time, initiating the "
                                    "next probe.",
                                    probe);
                            }
                        }
                    }

                    // Count the probes with a timed-out token send, for the
                    // send limit of the next probe (see
                    // detail::dijkstra_count_send_timeouts()). Besides its
                    // own sends, the initiator learns of timed-out sends from
                    // the token that came back: its report was stored (see
                    // dijkstra_termination()) before the promise the wait
                    // above returned on was fulfilled, or under the lock
                    // taken above. The flag may also have been set by a send
                    // of this locality that timed out in this probe.
                    bool const send_timed_out = own_send_timed_out ||
                        dijkstra_send_timed_out_.load(
                            std::memory_order_relaxed);
                    send_timeouts = detail::dijkstra_count_send_timeouts(
                        send_timeouts, send_timed_out, token_returned);
                    if (send_timed_out)
                    {
                        LRT_(info).format(
                            "runtime_support::dijkstra_termination_detection: "
                            "a token send of probe {} timed out (limit {} "
                            "ms), the next probe uses a limit of {} ms.",
                            probe, send_timeout.count(),
                            detail::dijkstra_extended_send_timeout(
                                start_send_timeout, max_send_timeout,
                                send_timeouts.timed_out_probes)
                                .count());
                    }
                }

                // Rule 3: After the completion of an unsuccessful probe, machine
                // nr.0 initiates a next probe.

                ++count;

                // Decide once whether to probe again and report off that same
                // answer, so the diagnostic can never disagree with the loop.
                reprobe = detail::dijkstra_should_reprobe(dijkstra_color_,
                    undeliverable_probes, max_undeliverable_probes);

                // The application's work may never end once it has failed,
                // see shutdown_all_after_error().
                if (application_failed())
                {
                    LRT_(info).format(
                        "runtime_support::dijkstra_termination_detection: "
                        "the application has failed, stop probing.");
                    reprobe = false;
                }
                else if (reprobe)
                {
                    LRT_(info).format(
                        "runtime_support::dijkstra_termination_detection: "
                        "After the completion of an unsuccessful probe, "
                        "initiate next probe.");

#if defined(HPX_HAVE_FORCE_DISCONNECT) && !defined(HPX_COMPUTE_DEVICE_CODE)
                    // A locality that is lost now stays registered with AGAS,
                    // and makes all probes unsuccessful. The application, which
                    // removes a lost locality otherwise (supervision only
                    // reports it), can't do that anymore. So look for such
                    // localities if the probes go on for long.
                    if (std::chrono::steady_clock::now() - last_asked >=
                        start_send_timeout)
                    {
                        // TCP goes on trying to connect for half a second
                        // before it reports that a locality refuses to, so a
                        // short limit doesn't apply here.
                        remove_lost_localities(ring, suspects,
                            (std::max) (start_send_timeout,
                                std::chrono::milliseconds(2000)));
                        last_asked = std::chrono::steady_clock::now();
                    }
#endif
                }
                else if (dijkstra_color_)
                {
                    // Still black and out of undeliverable probes, i.e. this
                    // locality is busy, and every other locality is gone.
                    // Report this loudly rather than blocking shutdown: the
                    // caller only logs the trial count, so giving up here
                    // lets the runtime shut down instead of probing forever.
                    // Termination is abandoned here, not confirmed, which is
                    // a deliberate best-effort relaxation for a ring that is
                    // missing localities. No other locality that may still
                    // be busy is passed over: a probe that skipped one does
                    // not count towards the bound.
                    LRT_(error).format(
                        "runtime_support::dijkstra_termination_detection: "
                        "could not deliver the termination token to any other "
                        "locality in {} consecutive probes, all other "
                        "localities are gone (trial {}); giving up so "
                        "shutdown can proceed.",
                        max_undeliverable_probes, count);
                }

            } while (reprobe);
        }

        return count;
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
    void runtime_support::shutdown_all(
        double const timeout, bool const after_error)
    {
        if (find_here() != hpx::find_root_locality())
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "runtime_support::shutdown_all",
                "shutdown_all should be invoked on the root locality only");
        }

        // Recorded also if a shutdown runs already, which switches to the
        // shutdown after an error then (see shutdown_all_after_error()).
        if (after_error)
        {
            enter_error_shutdown(get_locality_id());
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

        std::size_t count =
            application_failed() ? 0 : dijkstra_termination_detection();
        if (application_failed())
        {
            shutdown_all_after_error(timeout, false);
            return;
        }

        LRT_(info).format("runtime_support::shutdown_all: passed first "
                          "termination detection (count: {}).",
            count);

        // Execute registered shutdown functions on all localities. Ask for
        // the localities at each step: localities may have gone away (or
        // connected) since termination detection began, and may do so while
        // the shutdown functions run.
        invoke_shutdown_functions(find_all_localities(), true);
        invoke_shutdown_functions(find_all_localities(), false);

        LRT_(info).format(
            "runtime_support::shutdown_all: invoked shutdown functions");

        // Do a second round of termination detection to synchronize with all
        // work that was triggered by the invocation of the shutdown
        // functions.
        count = dijkstra_termination_detection();
        if (application_failed())
        {
            shutdown_all_after_error(timeout, true);
            return;
        }

        LRT_(info).format("runtime_support::shutdown_all: passed second "
                          "termination detection (count: {}).",
            count);

        shutdown_other_localities(timeout);

        // Now make sure this local locality gets shut down as well.
        // There is no need to respond...
        stop(timeout, hpx::invalid_id, false, false);
    }

    void runtime_support::shutdown_other_localities(double const timeout)
    {
        // Shut down all localities except the local one, we can't use
        // broadcast here as we have to handle the back parcel in a special
        // way.
        std::vector<hpx::id_type> locality_ids = find_all_localities();
        std::ranges::reverse(locality_ids);
        std::uint32_t const locality_id = get_locality_id();
        std::vector<hpx::future<void>> lazy_actions;

        for (hpx::id_type const& id : locality_ids)
        {
            if (locality_id == naming::get_locality_id_from_id(id))
            {
                continue;
            }

            using components::stubs::runtime_support;
            try
            {
                lazy_actions.emplace_back(
                    runtime_support::shutdown_async(id, timeout));
            }
            catch (hpx::exception const& e)
            {
                if (!hpx::parcelset::is_locality_lost_error(e))
                {
                    LRT_(warning).format(
                        "runtime_support::shutdown_other_localities: "
                        "ignoring the failure to reach locality {}: {}",
                        naming::get_locality_id_from_id(id),
                        hpx::get_error_what(e));
                }
            }
            catch (std::exception const& e)
            {
                LRT_(warning).format(
                    "runtime_support::shutdown_other_localities: ignoring the "
                    "failure to reach locality {}: {}",
                    naming::get_locality_id_from_id(id), e.what());
            }
            catch (...)
            {
                LRT_(warning).format(
                    "runtime_support::shutdown_other_localities: ignoring an "
                    "unknown failure to reach locality {}",
                    naming::get_locality_id_from_id(id));
            }
        }

        wait_all_log_shutdown_failures(
            lazy_actions, "runtime_support::shutdown_other_localities");

        LRT_(info).format("runtime_support::shutdown_all: all localities have "
                          "been shut down");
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

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    ///////////////////////////////////////////////////////////////////////////
    // A locality to which no call is made, but whose loss matters as if one
    // was: lost() is invoked when the locality is lost, unless the watch was
    // claimed before (see parcelset::detail::outstanding_call).
    struct runtime_support::locality_watch
      : parcelset::detail::outstanding_call
      , std::enable_shared_from_this<locality_watch>
    {
        locality_watch() = default;

        // Returns whether the locality was lost, the watch ends either way.
        [[nodiscard]] bool claim_lost()
        {
            return !claim_completion();
        }

    protected:
        virtual void lost() {}

    private:
        void add_call_reference() noexcept override
        {
            self_ = shared_from_this();
        }

        void release_call_reference() noexcept override
        {
            self_.reset();
        }

        void complete_abandoned(std::exception_ptr) override
        {
            lost();
        }

        // keeps the watch alive while it is tracked
        std::shared_ptr<locality_watch> self_;
    };

    namespace {

        // Start watching the given locality, throw if it is lost already.
        template <typename Watch>
        void start_watch(
            Watch& watch, std::uint32_t const locality_id, char const* function)
        {
            // Tracking first also covers a loss recorded before.
            watch.track(locality_id);
            if (parcelset::detail::was_locality_lost(locality_id))
            {
                // either this or the abandoning ends the watch
                (void) watch.claim_lost();
                HPX_THROW_EXCEPTION(hpx::error::locality_was_disconnected,
                    function, "locality {} was lost", locality_id);
            }
        }
    }    // namespace

    std::shared_ptr<runtime_support::locality_watch>
    runtime_support::watch_locality(hpx::id_type const& locality)
    {
        std::uint32_t const locality_id =
            naming::get_locality_id_from_id(locality);
        if (locality_id == agas::get_locality_id())
            return nullptr;

        auto watch = std::make_shared<locality_watch>();
        start_watch(*watch, locality_id,
            "runtime_support::create_named_component_at_home");

        // A tracked watch keeps itself alive. End it with the last reference
        // to the returned pointer, in case nobody asks whether the locality was
        // lost because the creation has failed before that.
        auto* const ptr = watch.get();
        return std::shared_ptr<locality_watch>(
            ptr, [watch = HPX_MOVE(watch)](locality_watch*) {
                (void) watch->claim_lost();
            });
    }

    bool runtime_support::was_lost(std::shared_ptr<locality_watch> const& watch)
    {
        return watch && watch->claim_lost();
    }

    ///////////////////////////////////////////////////////////////////////////
    // The object is deleted if its home is lost before the home confirms
    // having bound its id. If the object isn't constructed yet then, it is
    // deleted once it is.
    struct runtime_support::pending_named_component : locality_watch
    {
        explicit pending_named_component(naming::gid_type const& id)
          : id(naming::detail::get_stripped_gid(id))
        {
        }

        using registry_type = std::map<naming::gid_type,
            std::shared_ptr<pending_named_component>>;

        struct registry
        {
            hpx::spinlock mtx;
            registry_type entries;
        };

        static registry& get_registry()
        {
            static registry r;
            return r;
        }

        static std::shared_ptr<pending_named_component> find(
            naming::gid_type const& id)
        {
            auto& r = get_registry();
            std::lock_guard<hpx::spinlock> l(r.mtx);
            auto const it =
                r.entries.find(naming::detail::get_stripped_gid(id));
            return it == r.entries.end() ? nullptr : it->second;
        }

        // Ends the pending state: keeps the object or deletes it. The lock has
        // to be held, it is released.
        bool resolve(std::unique_lock<hpx::spinlock>& l, bool keep)
        {
            HPX_ASSERT(!done);
            done = true;
            naming::address const discard = keep ? naming::address() : address;
            address = naming::address();
            l.unlock();

            auto& r = get_registry();
            {
                std::lock_guard<hpx::spinlock> rl(r.mtx);
                r.entries.erase(id);
            }

            if (discard)
                components::server::destroy_component(id, discard);
            return keep;
        }

        // The home is lost: delete the object, or have it deleted once it is
        // constructed.
        void lost() override
        {
            std::unique_lock<hpx::spinlock> l(mtx);
            if (done)
                return;
            home_lost = true;
            if (address)
                resolve(l, false);
        }

        hpx::spinlock mtx;
        naming::gid_type const id;
        naming::address address;    // set once the object is constructed
        bool home_lost = false;
        bool done = false;
    };

    std::shared_ptr<runtime_support::pending_named_component>
    runtime_support::start_named_component(naming::gid_type const& id)
    {
        std::uint32_t const home = naming::get_locality_id_from_gid(id);
        if (home == agas::get_locality_id())
            return nullptr;    // nothing to watch, the home binds locally

        auto pending = std::make_shared<pending_named_component>(id);
        {
            auto& r = pending_named_component::get_registry();
            std::lock_guard<hpx::spinlock> l(r.mtx);
            r.entries.emplace(pending->id, pending);
        }

        try
        {
            start_watch(
                *pending, home, "runtime_support::create_named_component");
        }
        catch (...)
        {
            abort_named_component(pending);
            throw;
        }
        return pending;
    }

    naming::address runtime_support::add_named_component(
        std::shared_ptr<pending_named_component> const& pending,
        naming::address const& addr)
    {
        if (!pending)
            return addr;

        std::unique_lock<hpx::spinlock> l(pending->mtx);
        if (!pending->done && !pending->home_lost)
        {
            pending->address = addr;
            return addr;
        }

        // The home was lost while the object was constructed.
        if (!pending->done)
            pending->resolve(l, false);
        else
            l.unlock();
        components::server::destroy_component(pending->id, addr);
        HPX_THROW_EXCEPTION(hpx::error::locality_was_disconnected,
            "runtime_support::create_named_component",
            "the home of the object was lost before its id was bound");
    }

    void runtime_support::abort_named_component(
        std::shared_ptr<pending_named_component> const& pending) noexcept
    {
        if (!pending)
            return;

        // The object wasn't constructed: there is nothing to delete.
        (void) pending->claim_lost();
        std::unique_lock<hpx::spinlock> l(pending->mtx);
        if (!pending->done)
            pending->resolve(l, false);
    }

    bool runtime_support::confirm_named_component(
        naming::gid_type const& id, bool const bound)
    {
        auto const pending = pending_named_component::find(id);
        if (!pending)
            return false;    // deleted already, or kept before

        // If the home was taken for lost, the object is deleted (by lost(),
        // if the abandoning claimed the watch first).
        bool const home_lost = pending->claim_lost();
        std::unique_lock<hpx::spinlock> l(pending->mtx);
        if (pending->done)
            return false;
        if (home_lost)
            pending->home_lost = true;
        return pending->resolve(l, bound && !pending->home_lost);
    }
#endif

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
    void runtime_support::finish_calls_to_leaving_locality(
        [[maybe_unused]] std::uint32_t const locality_id)
    {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // If this locality leaves as well, all its threads have ended: none
        // waits for a call. The two would wait for each other otherwise, as
        // each has a call to the other one open, the one that ends up here.
        if (leaving_.load(std::memory_order_relaxed))
        {
            return;
        }

        if (!parcelset::detail::finish_calls_to_leaving_locality(
                locality_id, connection_cache_removal_timeout))
        {
            LRT_(warning).format(
                "runtime_support::finish_calls_to_leaving_locality: there are "
                "still calls to locality {}, which is about to leave",
                locality_id);
        }
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
    void runtime_support::run()
    {
        std::unique_lock<std::mutex> l(mtx_);
        stop_called_ = false;
        stop_done_ = false;
        terminated_ = false;
        stop_failure_ = std::exception_ptr();
        force_disconnected_ = false;
        shutdown_all_invoked_.store(false);

        // Relaxed is enough: no other locality is connected yet.
        leaving_.store(false, std::memory_order_relaxed);
        {
            std::lock_guard<hpx::spinlock> el(error_shutdown_mtx_);
            error_shutdown_ = error_shutdown_state{};
        }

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

    ///////////////////////////////////////////////////////////////////////////
    // The shutdown after hpx_main has thrown on some locality (#8967)
    namespace {

        // How long the root locality waits for the other localities to have
        // aborted their threads if no shutdown timeout limits it
        constexpr std::chrono::seconds abort_on_all_localities_limit(10);

        // How long aborted threads get to end before the threads that are
        // suspended (again) are aborted in the next round
        constexpr std::chrono::seconds abort_round_grace_period(1);

        // How long sending the batched reference counts is waited for
        constexpr std::chrono::seconds refcount_flush_limit(2);

        std::chrono::steady_clock::time_point deadline_after(
            std::chrono::steady_clock::duration const d)
        {
            return std::chrono::steady_clock::now() + d;
        }

        std::chrono::steady_clock::duration to_duration(double const s)
        {
            return std::chrono::duration_cast<
                std::chrono::steady_clock::duration>(
                std::chrono::duration<double>(s));
        }
    }    // namespace

    // After hpx_main has thrown on some locality, the application's work may
    // never end: a thread may wait for the failed locality (e.g. in a barrier
    // it doesn't reach anymore), and the termination detection would wait
    // for it forever. The root locality goes through these steps instead:
    //
    // 1. All localities abort their suspended threads and wait for their
    //    threads to end, within one deadline (the shutdown timeout, or
    //    abort_on_all_localities_limit). This comes before the shutdown
    //    functions: they may wait for such a thread, and they tear down what
    //    the application's threads use (e.g. the global barrier). The
    //    requests are sent from threads of their own (a connect may block),
    //    and handed on before the root aborts its own threads (which would
    //    abort the threads sending them). Each request carries the root's id,
    //    and switches the locality into the error shutdown.
    // 2. The (pre-)shutdown functions run. A locality aborts its suspended
    //    threads once before they start if that hasn't happened yet (its
    //    request may not have been handled in time). Once they have started,
    //    no abort round of step 1 runs there anymore: they must not be
    //    aborted.
    // 3. All localities are shut down, each aborts the threads suspended
    //    again before it stops (see shutdown()).
    //
    // A normal shutdown switches to this if the error is reported while it
    // runs: the termination detection stops probing then. If the shutdown
    // functions have run already, step 2 is skipped.
    void runtime_support::shutdown_all_after_error(
        double const timeout, bool const shutdown_functions_done)
    {
        LRT_(info).format("runtime_support::shutdown_all: the application has "
                          "failed, aborting suspended threads");

        std::uint32_t const here = get_locality_id();
        auto const deadline = deadline_after(timeout > 0.0 ?
                to_duration(timeout) :
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    abort_on_all_localities_limit));

        // step 1
        std::vector<hpx::future<hpx::future<void>>> requests;
        for (hpx::id_type const& id : find_all_localities())
        {
            if (naming::get_locality_id_from_id(id) != here)
            {
                requests.emplace_back(hpx::async([id, timeout, here] {
                    return hpx::async<abort_suspended_threads_action>(
                        id, timeout, here);
                }));
            }
        }

        std::vector<hpx::future<void>> answers;
        for (auto& f : requests)
        {
            if (f.wait_until(deadline) == hpx::future_status::ready)
            {
                answers.emplace_back(HPX_MOVE(f));
            }
        }

        abort_suspended_threads_until(timeout > 0.0, deadline, true);

        try
        {
            [[maybe_unused]] auto const unanswered =
                wait_all_ignore_disconnected_localities(answers,
                    (std::max) (deadline - std::chrono::steady_clock::now(),
                        std::chrono::steady_clock::duration::zero()));
        }
        catch (...)
        {
            LRT_(warning).format(
                "runtime_support::shutdown_all: a locality failed to abort "
                "its threads, ignoring");
        }

        // step 2
        if (!shutdown_functions_done)
        {
            invoke_shutdown_functions(find_all_localities(), true, here);
            invoke_shutdown_functions(find_all_localities(), false, here);
        }

        // step 3
        shutdown_other_localities(timeout);
        abort_suspended_threads_and_wait(timeout);
        stop(timeout, hpx::invalid_id, false, false);
    }

    bool runtime_support::enter_error_shutdown(std::uint32_t const requested_by)
    {
        // Only the root locality asks for the shutdown after an error, which
        // shuts the locality down next. Aborting its threads at any other
        // time would leave it running with its suspended work cancelled.
        std::uint32_t const root =
            naming::get_locality_id_from_id(hpx::find_root_locality());
        if (requested_by != root)
        {
            LRT_(warning).format(
                "runtime_support: ignoring the request of locality {} to abort "
                "suspended threads, only the root locality ({}) may ask for "
                "this",
                requested_by, root);
            return false;
        }

        std::lock_guard<hpx::spinlock> l(error_shutdown_mtx_);
        error_shutdown_.failed = true;
        return true;
    }

    bool runtime_support::application_failed()
    {
        std::lock_guard<hpx::spinlock> l(error_shutdown_mtx_);
        return error_shutdown_.failed;
    }

    void runtime_support::abort_suspended_threads(
        double const timeout, std::uint32_t const requested_by)
    {
        if (enter_error_shutdown(requested_by))
        {
            abort_suspended_threads_until(timeout > 0.0,
                deadline_after(to_duration(timeout > 0.0 ? timeout : 0.0)),
                true);
        }
    }

    void runtime_support::abort_suspended_threads_and_wait(double const timeout)
    {
        abort_suspended_threads_until(timeout > 0.0,
            deadline_after(to_duration(timeout > 0.0 ? timeout : 0.0)), false);
    }

    void runtime_support::flush_agas_reference_counts(
        std::chrono::steady_clock::duration const limit)
    {
        // Send the changes of reference counts AGAS still batches for this
        // locality, as the termination detection would: the objects they
        // release are destroyed then. The sends need the root locality, so
        // they run on a thread of their own, waited for at most the limit.
        // Aborting the suspended threads aborts that thread if it is late.
        hpx::future<void> flushed = hpx::async([] {
            error_code ec(throwmode::lightweight);
            naming::get_agas_client().start_shutdown(ec);
        });
        if (limit > std::chrono::steady_clock::duration::zero())
        {
            [[maybe_unused]] auto const status = flushed.wait_for(limit);
        }
    }

    bool runtime_support::abort_suspended_threads_once(
        bool const before_shutdown_functions)
    {
        // aborting doesn't suspend, it is done under the lock
        std::lock_guard<hpx::spinlock> l(error_shutdown_mtx_);
        if (before_shutdown_functions &&
            error_shutdown_.shutdown_functions_started)
        {
            return false;
        }
        hpx::applier::get_applier()
            .get_thread_manager()
            .abort_all_suspended_threads();
        error_shutdown_.aborted = true;
        return true;
    }

    void runtime_support::abort_suspended_threads_until(bool const use_timeout,
        std::chrono::steady_clock::time_point const deadline,
        bool const before_shutdown_functions)
    {
        // Supervision services end once told (see stop()), they don't have to
        // be aborted.
        notify_supervision_of_shutdown(false);

        auto flush_limit =
            std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                refcount_flush_limit);
        if (use_timeout)
        {
            flush_limit = (std::min) (flush_limit,
                deadline - std::chrono::steady_clock::now());
        }
        flush_agas_reference_counts(flush_limit);

        threads::threadmanager& tm =
            hpx::applier::get_applier().get_thread_manager();
        std::size_t const shutdown_check_count =
            util::get_entry_as<std::size_t>(
                get_runtime().get_config(), "hpx.shutdown_check_count", 10);

        // Abort in rounds, giving the aborted threads time to end between
        // them: a thread may suspend again while it unwinds (to report the
        // error, or to take the stack backtrace of the exception on another
        // thread), and aborting it again right away would interrupt that,
        // endlessly. The first round runs even if no time is left, without
        // waiting then. A zero wait would mean no limit.
        for (bool first_round = true; /**/; first_round = false)
        {
            auto round =
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    abort_round_grace_period);
            bool no_time_left = false;
            if (use_timeout)
            {
                auto const left = deadline - std::chrono::steady_clock::now();
                no_time_left =
                    left <= std::chrono::steady_clock::duration::zero();
                if (no_time_left && !first_round)
                {
                    break;
                }
                round = (std::min) (round, left);
            }

            if (!abort_suspended_threads_once(before_shutdown_functions))
            {
                LRT_(info).format(
                    "runtime_support: the shutdown functions have started, "
                    "stop aborting suspended threads");
                break;
            }

            if (no_time_left ||
                util::detail::yield_while_count_timeout(
                    [&tm] {
                        [[maybe_unused]] auto const result =
                            tm.cleanup_terminated(true);
                        return tm.is_busy();
                    },
                    shutdown_check_count, hpx::chrono::steady_duration(round),
                    "runtime_support::abort_suspended_threads_until"))
            {
                break;
            }
        }
    }

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    void runtime_support::tell_others_of_leaving()
    {
        using action_type = finish_calls_to_leaving_locality_action;

        std::vector<hpx::id_type> const others = find_remote_localities();

        // Tells the others that wait for this locality that it doesn't wait
        // for them. Only set here: before, a thread may wait for a call.
        leaving_.store(true, std::memory_order_relaxed);

        std::vector<hpx::future<void>> finished;
        finished.reserve(others.size());
        for (hpx::id_type const& id : others)
        {
            // on a thread of its own, see post_notification
            finished.emplace_back(
                hpx::async([id, here = agas::get_locality_id()] {
                    return hpx::async(action_type(), id, here);
                }));
        }

        // An unreachable locality mustn't keep this one from leaving. The
        // others give up after the same time. An error means that there is
        // nobody to wait for.
        auto const deadline =
            std::chrono::steady_clock::now() + connection_cache_removal_timeout;
        for (hpx::future<void> const& f : finished)
        {
            f.wait_until(deadline);
        }
    }
#endif

    void runtime_support::stop(double timeout, hpx::id_type const& respond_to,
        bool remove_from_remote_caches, bool force_disconnect)
    {
        auto const reply_with_error = [](hpx::id_type const& id,
                                          std::exception_ptr const& failure) {
            hpx::detail::try_catch_exception_ptr(
                [&] { hpx::set_lco_error(id, failure); },
                [](std::exception_ptr const&) {});
        };

        auto const reply_with_success = [](hpx::id_type const& id) {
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
            if (agas::is_local_address_cached(id, addr))
            {
                // this should never happen
                HPX_ASSERT(false);
            }
#if defined(HPX_HAVE_NETWORKING)
            else
            {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
                // apply remotely, parcel is sent synchronously
                hpx::detail::post_r_sync<action_type>(HPX_MOVE(addr), id);
#else
                HPX_ASSERT(false);
#endif
            }
#endif
        };

        std::unique_lock<std::mutex> l(mtx_);
        if (stop_called_)
        {
            if (!respond_to)
            {
                return;
            }

            // A previous call already claimed stopping this locality. Answer
            // this caller as well: a locality whose disconnect failed part
            // way still has to answer when another locality later shuts it
            // down. A first call that is still running is waited for by
            // this locality itself, so don't block here: this thread would
            // keep the locality busy and the first call from finishing.
            std::exception_ptr const failure =
                stop_done_ ? stop_failure_ : std::exception_ptr();
            l.unlock();
            if (failure)
            {
                reply_with_error(respond_to, failure);
            }
            else
            {
                try
                {
                    reply_with_success(respond_to);
                }
                catch (...)
                {
                    reply_with_error(respond_to, std::current_exception());
                }
            }
            return;
        }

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

            bool const removed = force_disconnected_;
            stop_called_ = true;
            {
                // wait() must be released even if a shutdown step throws.
                // The unlock guard reacquires mtx_ before this guard runs.
                auto signal_done =
                    hpx::experimental::scope_exit([this]() noexcept {
                        stop_done_ = true;
                        wait_condition_.notify_all();
                    });
                unlock_guard<std::mutex> ul(mtx_);
                bool reply_sent = false;
                std::exception_ptr failure;
                try
                {
                    notify_supervision_of_shutdown(removed);
                    components::cleanup_logging();

                    applier::applier& appl = hpx::applier::get_applier();
                    threads::threadmanager& tm = appl.get_thread_manager();
                    agas::addressing_service& agas_client =
                        naming::get_agas_client();
                    error_code ec(throwmode::lightweight);

                    if (timeout == -1.0)
                    {
                        timeout = 0.0;
                    }

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
                    // The locality that called hpx::force_disconnect() makes all
                    // others drop this one right after it told it to stop: replies
                    // to the calls this locality made may not arrive anymore. The
                    // wait for the threads below must not wait for them. Complete
                    // these calls, and the ones made from now on, with
                    // locality_was_disconnected. The calls are still sent.
                    if (force_disconnect)
                    {
                        parcelset::detail::abandon_all_outstanding_calls();
                    }
#endif

                    auto const duration_timeout = hpx::chrono::steady_duration(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::duration<double>(timeout)));

                    util::runtime_configuration const& cfg =
                        get_runtime().get_config();
                    std::size_t const shutdown_check_count =
                        util::get_entry_as<std::size_t>(
                            cfg, "hpx.shutdown_check_count", 10);
                    bool const success =
                        util::detail::yield_while_count_timeout(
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

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
                    // This locality has nothing to do anymore, but calls may
                    // be on their way to it still. It would drop the ones that
                    // arrive after its threads have stopped, and their callers
                    // would wait forever. Leave once the others have the
                    // results of all calls they made.
                    if (remove_from_remote_caches && !force_disconnect)
                    {
                        // This is best effort: whatever fails here mustn't
                        // keep this locality from leaving. Another one may
                        // have left just now, for instance, and can't be
                        // resolved anymore.
                        hpx::detail::try_catch_exception_ptr(
                            [&] { tell_others_of_leaving(); },
                            [](std::exception_ptr const& e) {
                                LRT_(warning).format(
                                    "runtime_support::stop: could not tell the "
                                    "other localities that this one leaves: {}",
                                    hpx::get_error_what(e));
                            });
                    }
#endif

                    // Drop the locality from the partition table.
                    naming::gid_type const here =
                        agas_client.get_local_locality();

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
                        reply_with_success(respond_to);
                        reply_sent = true;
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
                catch (...)
                {
                    failure = std::current_exception();
                }
                if (failure)
                {
                    stop_failure_ = failure;
                    if (respond_to && !reply_sent)
                    {
                        // The error reply is best effort: the parcelport may
                        // stop before the posted parcel reaches the initiator.
                        reply_with_error(respond_to, failure);
                    }
                    std::rethrow_exception(failure);
                }
            }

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

    bool runtime_support::remove_locality(hpx::id_type const& locality,
        [[maybe_unused]] double const notify_timeout, error_code& ec)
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
        future<void> sent =
            post_notification([locality, respond_to, notify_timeout](
                                  indirect_packaged_task&& ipt) {
                hpx::post_cb(action_type(), locality, HPX_MOVE(ipt), -1.0,
                    respond_to, true, notify_timeout);
            });

        // Bounded wait: don't let an unreachable/partitioned locality block
        // forced cleanup indefinitely. Best-effort - ignore timeout/errors.
        // The removed locality uses the same limit, see shutdown().
        auto const deadline = std::chrono::steady_clock::now() +
            to_notify_timeout(notify_timeout);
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

    void runtime_support::call_shutdown_functions(
        bool const pre_shutdown, std::uint32_t const after_error_requested_by)
    {
        // After an error, the suspended threads are aborted once before the
        // shutdown functions start, if that hasn't happened yet; from then on
        // no early abort round runs (see shutdown_all_after_error()). The
        // batched reference counts go first, as in every abort, outside the
        // lock (sending them suspends).
        if (after_error_requested_by != naming::invalid_locality_id)
        {
            enter_error_shutdown(after_error_requested_by);
        }

        auto const abort_pending = [this] {
            return error_shutdown_.failed && !error_shutdown_.aborted &&
                !error_shutdown_.shutdown_functions_started;
        };

        bool pending = false;
        {
            std::lock_guard<hpx::spinlock> l(error_shutdown_mtx_);
            pending = abort_pending();
        }
        if (pending)
        {
            flush_agas_reference_counts(
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    refcount_flush_limit));
        }
        {
            std::lock_guard<hpx::spinlock> l(error_shutdown_mtx_);
            if (abort_pending())
            {
                hpx::applier::get_applier()
                    .get_thread_manager()
                    .abort_all_suspended_threads();
                error_shutdown_.aborted = true;
            }
            error_shutdown_.shutdown_functions_started = true;
        }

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
    // The factory of a plugin loaded on this locality, whatever its kind, for
    // the kinds of plugins an application defines (see
    // hpx::get_plugin_factory). A disabled plugin is known, but has no factory
    // to hand out.
    namespace {

        // Owns the copy of a factory that get_plugin_factory hands out. The
        // application may keep it after the runtime has stopped, and release
        // the last reference to the factory then. As the runtime does (see
        // runtime_support::plugin_factory), this keeps the plugin's library
        // loaded until the factory's destructor, code of that library, has
        // returned.
        struct plugin_factory_owner
        {
            explicit plugin_factory_owner(
                std::shared_ptr<plugins::plugin_factory_base> f) noexcept
              : factory(HPX_MOVE(f))
            {
            }

            plugin_factory_owner(plugin_factory_owner const&) = delete;
            plugin_factory_owner(plugin_factory_owner&&) = delete;
            plugin_factory_owner& operator=(
                plugin_factory_owner const&) = delete;
            plugin_factory_owner& operator=(plugin_factory_owner&&) = delete;

            ~plugin_factory_owner()
            {
                [[maybe_unused]] auto const module = factory->get_module();
                factory.reset();
            }

            std::shared_ptr<plugins::plugin_factory_base> factory;
        };
    }    // namespace

    std::shared_ptr<plugins::plugin_factory_base>
    runtime_support::get_plugin_factory(std::string const& name, error_code& ec)
    {
        {
            std::unique_lock<plugin_map_mutex_type> l(p_mtx_);

            plugin_map_type::const_iterator const it = plugins_.find(name);
            if (it != plugins_.end() && it->second.first &&
                it->second.isenabled)
            {
                if (&ec != &throws)
                    ec = make_success_code();

                // shares the ownership of the owner, points to the factory
                auto owner =
                    std::make_shared<plugin_factory_owner>(it->second.first);
                plugins::plugin_factory_base* const factory =
                    owner->factory.get();
                return {HPX_MOVE(owner), factory};
            }
        }

        HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
            "runtime_support::get_plugin_factory",
            "no plugin with the name '{}' is loaded and enabled on this "
            "locality",
            name);
        return {};
    }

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
