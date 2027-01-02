//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DISTRIBUTED_RUNTIME)

#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/supervision.hpp>

#include <hpx/init_runtime/pre_main.hpp>

#include <cstddef>
#include <exception>
#include <functional>
#include <string>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::detail {

    static void garbage_collect_non_blocking()
    {
        return ::hpx::agas::garbage_collect_non_blocking();
    }

    static void garbage_collect()
    {
        return ::hpx::agas::garbage_collect();
    }

#if defined(HPX_HAVE_SUPERVISION)
    // get_supervision_manager() only returns a reference to the runtime's own
    // member, and with no pending waiters this merely acquires a lock, so this
    // is cheap even if supervision is never used.
    static void cancel_supervision_waiters()
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::supervision::get_supervision_manager().cancel_all_waiters(ec);
        if (ec)
        {
            LRT_(warning).format("pre-shutdown: failed to cancel pending "
                                 "supervision waiters: {}",
                ec.get_message());
        }
    }

    // post_main() runs on worker localities as soon as their (empty) hpx_main
    // returns, which is long before the application shuts down. Tidy up here
    // instead, at pre-shutdown, when every locality is actually going away.
    static void tidy_supervision()
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::supervision::get_supervision_manager().tidy(ec);
        if (ec)
        {
            LRT_(warning).format(
                "pre-shutdown: failed to tidy supervision state: {}",
                ec.get_message());
        }
    }
#endif

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    // Detaching the global barrier releases its communicator, which queues a
    // decref for the communicator id. The final garbage_collect() shutdown
    // function has already run at this point, so flush that decref here.
    static void detach_global_barrier()
    {
        hpx::distributed::barrier::get_global_barrier().detach();
        garbage_collect();
    }

    // post_main() runs on worker localities as soon as their (empty) hpx_main
    // returns, so detaching there breaks later remote uses of the global
    // barrier (see #6430). Register the detach as a shutdown function only
    // once pre-shutdown starts: shutdown functions run in registration order,
    // so this places it after every pre-shutdown and shutdown function that
    // was registered before shutdown started. The global barrier can be used
    // from those functions on the locality that registered them, but not from
    // shutdown functions that are themselves registered during pre-shutdown
    // or shutdown. Shutdown functions run concurrently on all localities, so
    // an action sent from a shutdown function to another locality may find
    // the global barrier already detached there.
    static void register_global_barrier_detach()
    {
        register_shutdown_function(&detach_global_barrier);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // Install performance counter startup functions for core subsystems.
    static void register_counter_types()
    {
        auto& agas_client = naming::get_agas_client();
        performance_counters::register_agas_counter_types(agas_client);
        agas_client.register_server_instances();
        lbt_ << "(2nd stage) pre_main: registered AGAS client-side "
                "performance counter types";

#if defined(HPX_HAVE_SUPERVISION)
        auto const& supervision_manager =
            supervision::get_supervision_manager();
        supervision_manager.register_server_instance();
        lbt_ << "(2nd stage) pre_main: registered supervision infrastructure";
#endif

        get_runtime_distributed().register_counter_types();
        lbt_ << "(2nd stage) pre_main: registered runtime performance "
                "counter types";

        performance_counters::register_threadmanager_counter_types(
            threads::get_thread_manager());
        lbt_ << "(2nd stage) pre_main: registered thread-manager performance "
                "counter types";

#if defined(HPX_HAVE_NETWORKING)
        performance_counters::register_parcelhandler_counter_types(
            applier::get_applier().get_parcel_handler());
        lbt_ << "(2nd stage) pre_main: registered parcelset performance "
                "counter types";
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_NETWORKING)
    static void register_message_handlers()
    {
        runtime_distributed& rtd = get_runtime_distributed();
        for (auto const& t :
            parcelset::detail::get_message_handler_registrations())
        {
            if (hpx::get<2>(t))
            {
                error_code ec(throwmode::lightweight);
                rtd.register_message_handler(
                    hpx::get<0>(t), hpx::get<1>(t), ec);
            }
            else
            {
                rtd.register_message_handler(
                    hpx::get<0>(t), hpx::get<1>(t), hpx::throws);
            }
        }
        lbt_ << "(3rd stage) pre_main: registered message handlers";
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // A locality launched by another one (for instance by
    // hpx::components::process::launch_connecting_locality) is given a name in
    // HPX_ON_STARTUP_WAIT_ON_LATCH (hpx.on_startup.wait_on_latch). Once it has
    // started, it sends its id to the promise the launching locality has
    // registered under that name, which tells the launcher that it runs and
    // which locality it is, in one step. (The names stem from the latch that
    // was used before, which carried no id.)
    static void report_startup(std::string const& name)
    {
        lbt_ << "(6th stage) pre_main: about to report startup to: " << name;

        // The launcher registers the name once it has started this process,
        // possibly only after this locality looks for it: wait for it.
        hpx::id_type const startup =
            agas::on_symbol_namespace_event(name, true).get();

        // Send this locality's id and wait for it to be delivered, so that a
        // failure is reported here. (The launcher's promise holds an
        // hpx::id_type, sent as such.)
        using set_value_action = lcos::base_lco_with_value<hpx::id_type,
            hpx::id_type>::set_value_action;
        hpx::async(set_value_action(), startup, hpx::find_here()).get();

        lbt_ << "(6th stage) pre_main: reported startup to: " << name;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Implements second and third stage bootstrapping.
    int pre_main(runtime_mode mode)
    {
        // The termination detection reads its settings only when the
        // application shuts down. Reject invalid ones now, before this
        // locality takes part in anything (see
        // runtime_support::check_termination_detection_settings()).
        components::server::runtime_support::
            check_termination_detection_settings();

        // Register pre-shutdown and shutdown functions to flush pending
        // reference counting operations.
        register_pre_shutdown_function(&garbage_collect_non_blocking);
        register_shutdown_function(&garbage_collect);

#if defined(HPX_HAVE_SUPERVISION)
        // Invalidate any still pending await_terminal() waiters while the
        // runtime is active, their continuations may need to spawn threads.
        register_pre_shutdown_function(&cancel_supervision_waiters);

        // Tidy supervision state on every locality at actual shutdown; see
        // tidy_supervision() for why post_main() is not the right place.
        register_pre_shutdown_function(&tidy_supervision);
#endif

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        register_pre_shutdown_function(&register_global_barrier_detach);
#endif

        using components::stubs::runtime_support;

        agas::addressing_service& agas_client = naming::get_agas_client();
        runtime& rt = get_runtime();

        int exit_code = 0;
        if (runtime_mode::connect == mode)
        {
            lbt_ << "(2nd stage) pre_main: locality is in connect mode, "
                    "skipping 2nd and 3rd stage startup synchronization";
            lbt_ << "(2nd stage) pre_main: addressing services enabled";

            // Load components, so that we can use the barrier LCO.
            exit_code = runtime_support::load_components(find_here());
            lbt_ << "(2nd stage) pre_main: loaded components"
                 << (exit_code ? ", application exit has been requested" : "");

            // Work on registration requests for message handler plugins
#if defined(HPX_HAVE_NETWORKING)
            register_message_handlers();
#endif
            // Register all counter types before the startup functions are being
            // executed.
            register_counter_types();

            rt.set_state(hpx::state::pre_startup);
            runtime_support::call_startup_functions(find_here(), true);
            lbt_ << "(3rd stage) pre_main: ran pre-startup functions";

            rt.set_state(hpx::state::startup);
            runtime_support::call_startup_functions(find_here(), false);
            lbt_ << "(4th stage) pre_main: ran startup functions";
        }
        else
        {
            lbt_ << "(2nd stage) pre_main: addressing services enabled";

            // Load components, so that we can use the barrier LCO.
            exit_code = runtime_support::load_components(find_here());
            lbt_ << "(2nd stage) pre_main: loaded components"
                 << (exit_code ? ", application exit has been requested" : "");

            // Second and third stage barrier creation.
            if (agas_client.is_bootstrap())
            {
                naming::gid_type console_;
                if (HPX_UNLIKELY(!agas_client.get_console_locality(console_)))
                {
                    HPX_THROW_EXCEPTION(hpx::error::network_error, "pre_main",
                        "no console locality registered");
                }

                lbt_ << "(2nd stage) pre_main: creating 2nd and 3rd stage boot "
                        "barriers";
            }
            else    // Hosted.
            {
                lbt_ << "(2nd stage) pre_main: finding 2nd and 3rd stage boot "
                        "barriers";
            }

#if !defined(HPX_COMPUTE_DEVICE_CODE)
            // create predefined communicator, but only if locality is not
            // connecting late
            if (hpx::get_config_entry("hpx.runtime_mode",
                    get_runtime_mode_name(runtime_mode::console)) !=
                get_runtime_mode_name(runtime_mode::connect))
            {
                hpx::collectives::detail::create_global_communicator();
            }

            // create our global barrier...
            hpx::distributed::barrier::get_global_barrier() =
                hpx::distributed::barrier::create_global_barrier();

            // Second stage bootstrap synchronizes component loading across all
            // localities, ensuring that the component namespace tables are fully
            // populated before user code is executed.
            distributed::barrier::synchronize();
            lbt_ << "(2nd stage) pre_main: passed 2nd stage boot barrier";

            auto const num_localities =
                static_cast<std::size_t>(rt.get_config().get_num_localities());
            auto const this_locality =
                static_cast<std::size_t>(hpx::get_locality_id());

            std::exception_ptr registration_exception;
            try
            {
                // Work on registration requests for message handler plugins
#if defined(HPX_HAVE_NETWORKING)
                register_message_handlers();
#endif
                // Register all counter types before the startup functions are being
                // executed.
                register_counter_types();
            }
            catch (...)
            {
                registration_exception = std::current_exception();
            }

            // Second stage bootstrap synchronizes performance counter loading
            // across all localities.
            distributed::barrier::synchronize();
            lbt_ << "(3rd stage) pre_main: passed 3rd stage boot barrier";

            bool any_registration_error = (registration_exception != nullptr);
            if (num_localities > 1)
            {
                any_registration_error = hpx::collectives::all_reduce(
                    hpx::launch::sync, "/0/hpx/registration_status",
                    any_registration_error, std::logical_or<bool>{},
                    hpx::collectives::num_sites_arg(num_localities),
                    hpx::collectives::this_site_arg(this_locality));
            }

            std::exception_ptr startup_exception;
            if (!any_registration_error)
            {
                try
                {
                    runtime_support::call_startup_functions(find_here(), true);
                    lbt_ << "(3rd stage) pre_main: ran pre-startup functions";
                }
                catch (...)
                {
                    startup_exception = std::current_exception();
                }
            }

            // Third stage separates pre-startup and startup function phase.
            distributed::barrier::synchronize();
            lbt_ << "(4th stage) pre_main: passed 4th stage boot barrier";

            bool any_pre_startup_error = (startup_exception != nullptr);
            if (!any_registration_error && num_localities > 1)
            {
                any_pre_startup_error = hpx::collectives::all_reduce(
                    hpx::launch::sync, "/0/hpx/pre_startup_status",
                    any_pre_startup_error, std::logical_or<bool>{},
                    hpx::collectives::num_sites_arg(num_localities),
                    hpx::collectives::this_site_arg(this_locality));
            }

            if (!any_registration_error && !any_pre_startup_error)
            {
                try
                {
                    runtime_support::call_startup_functions(find_here(), false);
                    lbt_ << "(4th stage) pre_main: ran startup functions";
                }
                catch (...)
                {
                    startup_exception = std::current_exception();
                }
            }

            // Forth stage bootstrap synchronizes startup functions across all
            // localities. This is done after component loading to guarantee that
            // all user code, including startup functions, are only run after the
            // component tables are populated.
            distributed::barrier::synchronize();
            lbt_ << "(5th stage) pre_main: passed 5th stage boot barrier";

            bool any_startup_error = (startup_exception != nullptr);
            if (!any_registration_error && !any_pre_startup_error &&
                num_localities > 1)
            {
                any_startup_error = hpx::collectives::all_reduce(
                    hpx::launch::sync, "/0/hpx/startup_status",
                    any_startup_error, std::logical_or<bool>{},
                    hpx::collectives::num_sites_arg(num_localities),
                    hpx::collectives::this_site_arg(this_locality));
            }

            if (registration_exception)
            {
                std::rethrow_exception(registration_exception);
            }
            if (any_registration_error)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status, "pre_main",
                    "a registration function failed on a remote locality");
            }
            if (startup_exception)
            {
                std::rethrow_exception(startup_exception);
            }
            if (any_pre_startup_error || any_startup_error)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status, "pre_main",
                    "a startup function failed on a remote locality");
            }
#endif
        }

        // Enable logging. Even if we terminate at this point we will see all
        // pending log messages so far.
        components::activate_logging();
        lbt_ << "(last stage) pre_main: activated logging";

        // Any error in post-command line handling or any explicit --exit command
        // line option will cause the application to terminate at this point.
        if (exit_code)
        {
            // A locality that has connected to a running application leaves
            // alone, it must not end that application.
            if (runtime_mode::connect == mode)
            {
                auto* const support =
                    static_cast<components::server::runtime_support*>(
                        get_runtime_distributed().get_runtime_support_lva());

                support->call_shutdown_functions(true);
                support->call_shutdown_functions(false);
                support->stop(-1.0, hpx::invalid_id, true, false);
                return exit_code;
            }

            // If load_components returns false, shutdown the system. This
            // essentially only happens if the command line contained --exit.
            runtime_support::shutdown_all(
                naming::get_id_from_locality_id(agas::booststrap_prefix), -1.0);
            return exit_code;
        }

        // Report this locality's id to the locality that launched it, if
        // asked to (see hpx::components::process::wait_on_latch)
        if (std::string const name =
                get_config_entry("hpx.on_startup.wait_on_latch", "");
            !name.empty())
        {
            report_startup(name);
        }

        return 0;
    }

    void post_main()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        // destroy predefined communicators
        hpx::collectives::detail::reset_global_communicator();
        hpx::collectives::detail::reset_local_communicator();
        hpx::collectives::detail::reset_world_channel_communicator();
        hpx::collectives::detail::reset_cached_channel_communicators();
#endif
    }
}    // namespace hpx::detail

#endif
