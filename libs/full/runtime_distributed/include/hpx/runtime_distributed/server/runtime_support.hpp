//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2011-2017 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/runtime_distributed/detail/dijkstra_termination_token.hpp>
#include <hpx/runtime_distributed/find_here.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::components::server {

    ///////////////////////////////////////////////////////////////////////////
    /// Implements runtime-support operations on a locality.
    ///
    /// A locality hosts the components living on it: AGAS asks it to delete
    /// them once they have no references anymore (see component_host).
    HPX_CXX_EXPORT class runtime_support : public component_host
    {
    private:
        using plugin_map_mutex_type = hpx::spinlock;

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // Watches a locality for being lost while a named object is created
        // (see create_named_component and create_named_component_at_home)
        struct locality_watch;

        // A named object created here whose id its home hasn't bound yet
        // (see create_named_component)
        struct pending_named_component;

        static std::shared_ptr<pending_named_component> start_named_component(
            naming::gid_type const& id);
        static naming::address add_named_component(
            std::shared_ptr<pending_named_component> const& pending,
            naming::address const& addr);
        static void abort_named_component(
            std::shared_ptr<pending_named_component> const& pending) noexcept;

        static std::shared_ptr<locality_watch> watch_locality(
            hpx::id_type const& locality);
        [[nodiscard]] static bool was_lost(
            std::shared_ptr<locality_watch> const& watch);
#endif

        struct plugin_factory
        {
            plugin_factory(
                std::shared_ptr<plugins::plugin_factory_base> const& f,
                bool enabled)
              : first(f)
              , isenabled(enabled)
            {
            }

            plugin_factory(plugin_factory const&) = default;
            plugin_factory(plugin_factory&&) = default;
            plugin_factory& operator=(plugin_factory const&) = default;
            plugin_factory& operator=(plugin_factory&&) = default;

            // The factory may be the last object that keeps its plugin's
            // library loaded, and releases its reference from its destructor,
            // code of that library. The library is kept loaded here until the
            // factory is gone, so that it is unloaded by this code instead.
            ~plugin_factory()
            {
                [[maybe_unused]] auto const module =
                    first ? first->get_module() : util::plugin::dll_handle();
                first.reset();
            }

            std::shared_ptr<plugins::plugin_factory_base> first;
            bool isenabled;
        };
        using plugin_factory_type = plugin_factory;
        using plugin_map_type = std::map<std::string, plugin_factory_type>;

        using modules_map_type = std::map<std::string, hpx::util::plugin::dll>;
        using static_modules_type = std::vector<static_factory_load_data_type>;

    public:
        using type_holder = runtime_support;

        static component_type get_component_type()
        {
            return components::get_component_type<runtime_support>();
        }
        static void set_component_type(component_type t)
        {
            components::set_component_type<runtime_support>(t);
        }

        // constructor
        explicit runtime_support(hpx::util::runtime_configuration& cfg);

        ~runtime_support() override
        {
            tidy();
        }

        // Delete the given component living on this locality, it has no
        // references anymore
        void destroy_component(
            naming::gid_type const& gid, naming::address const& addr) override;

        /// \brief finalize() will be called just before the instance gets
        ///        destructed
        static constexpr void finalize() {}

        void delete_function_lists();
        void tidy();

        // This component type requires valid locality id for its actions to
        // be invoked
        static bool is_target_valid(hpx::id_type const& id)
        {
            return naming::is_locality(id);
        }

        ///////////////////////////////////////////////////////////////////////
        // exposed functionality of this component

        /// \brief Actions to create new objects
        template <typename Component>
        naming::gid_type create_component();

        template <typename Component, typename T, typename... Ts>
        naming::gid_type create_component(T v, Ts... vs);

        template <typename Component, typename... Ts>
        std::vector<naming::gid_type> bulk_create_component(
            std::size_t count, Ts... vs);

        template <typename Component, typename... Ts>
        std::vector<naming::gid_type> bulk_create_component_with_count(
            std::size_t count, Ts... vs);

        template <typename Component>
        naming::gid_type copy_create_component(
            std::shared_ptr<Component> const& p, bool);

        template <typename Component>
        naming::address migrate_component_to_here(
            std::shared_ptr<Component> const& p, hpx::id_type);

        /// \brief Creates a new object here that is named by another locality
        ///
        /// The object is given the id \a id, which the locality managing it
        /// (its home) allocated from its own range. The id is not bound to
        /// the object here: the home binds it once this returns the object's
        /// address (see named_target_distribution_policy).
        template <typename Component, typename... Ts>
        naming::address create_named_component(
            naming::gid_type const& id, Ts... vs);

        /// \brief Creates a new object on \a target, named by this locality
        ///
        /// This locality becomes the object's home: it allocates the id,
        /// has the object created on \a target and binds the id here (see
        /// components::create_named_async). Used when the locality creating
        /// the object is not the one that should manage its name.
        ///
        /// \a caller is the locality the object is created for: it gets the
        /// object's id, which owns the object from then on.
        template <typename Component, typename... Ts>
        hpx::future<hpx::id_type> create_named_component_at_home(
            hpx::id_type const& target, hpx::id_type const& caller, Ts... vs);

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        /// \brief Tells whether the home of a named object created here has
        ///        bound its id
        ///
        /// Until then the object is pending: it is deleted if its home is
        /// lost, as nobody could reach or release it otherwise. If \a bound is
        /// false, the home gives up the object: it is deleted if it is still
        /// pending, otherwise nothing happens. Returns whether the object was
        /// pending and is kept. If not, the home has to unbind the id again.
        bool confirm_named_component(naming::gid_type const& id, bool bound);
#endif

        /// \brief Gracefully shutdown this runtime system instance
        ///
        /// \param force_disconnect  Whether another locality removes this one
        ///                  with hpx::force_disconnect().
        /// \param notify_timeout  How long that locality waits for this one, in
        ///                  seconds. Negative: the default (see
        ///                  remove_locality()).
        void shutdown(double timeout, hpx::id_type const& respond_to,
            bool force_disconnect, double notify_timeout);

        /// \brief Gracefully shutdown runtime system instances on all localities
        ///
        /// \param after_error [in] hpx_main has thrown on some locality (see
        ///        runtime::finalize_after_error()): shut down without waiting
        ///        for the application's work to end, see
        ///        shutdown_all_after_error().
        void shutdown_all(double timeout, bool after_error);

        /// \brief Action: abort the suspended threads of this locality and
        ///        wait for its threads to end, after the application has
        ///        failed (see shutdown_all_after_error())
        ///
        /// \param requested_by [in] The id of the requesting locality, only
        ///        a request of the root locality is accepted.
        void abort_suspended_threads(
            double timeout, std::uint32_t requested_by);

        /// \brief Shutdown this runtime system instance
        [[noreturn]] void terminate(hpx::id_type const& respond_to);

        void terminate_act(hpx::id_type const& id)
        {
            terminate(id);
        }

        /// \brief Shutdown runtime system instances on all localities
        [[noreturn]] void terminate_all();

        void terminate_all_act()
        {
            terminate_all();
        }

        /// \brief Retrieve configuration information
        util::section get_config();

        /// \brief Load all components on this locality.
        int load_components();

        void call_startup_functions(bool pre_startup);

        /// \brief Run the pre-shutdown (\a pre_shutdown is true) or the
        ///        shutdown functions of this locality.
        ///
        /// Each list runs at most once per runtime, and the shutdown
        /// functions only after the pre-shutdown functions have finished,
        /// whichever of the entry points calls this first (hpx::finalize(),
        /// hpx::disconnect(), or hpx::force_disconnect() removing this
        /// locality). A caller that finds a list being run (or already run)
        /// by another one waits for it to finish instead of running it
        /// again, so that it never continues tearing down the runtime
        /// underneath callbacks that still run.
        ///
        /// \param after_error_requested_by [in] The id of the root locality
        ///        if the application has failed (see
        ///        shutdown_all_after_error()), naming::invalid_locality_id
        ///        otherwise.
        void call_shutdown_functions(bool pre_shutdown,
            std::uint32_t after_error_requested_by =
                naming::invalid_locality_id);

        /// \brief Force a garbage collection operation in the AGAS layer.
        void garbage_collect();

        /// \brief Create the given performance counter instance.
        naming::gid_type create_performance_counter(
            performance_counters::counter_info const& info);

        /// \brief Remove the given locality from our connection cache
        ///
        /// \param gid The global identifier of the locality to remove.
        /// \param eps The endpoints cached for the locality.
        /// \param forced  Whether the locality was removed with
        ///                hpx::force_disconnect (instead of leaving).
        void remove_from_connection_cache(naming::gid_type const& gid,
            parcelset::endpoints_type const& eps, bool forced);

        /// \brief The given locality is about to leave (hpx::disconnect).
        ///        Returns once no call of this locality to it is on its way
        ///        anymore, so that it can stop its threads. New calls to it
        ///        fail from now on.
        void finish_calls_to_leaving_locality(std::uint32_t locality_id);

        /// \brief termination detection
#if defined(HPX_HAVE_NETWORKING)
        //
        // The token carries the probe it belongs to (\a probe, numbered by
        // the initiator) and the ring the initiator built for that probe
        // (\a ring, see detail::dijkstra_make_ring()). A token of a probe a
        // locality has already seen (a duplicate, e.g. of a send that timed
        // out but was delivered anyway) or of an earlier probe is dropped.
        //
        // It also carries the time limit for handing it on in this probe
        // (\a send_timeout_ms, in milliseconds, chosen by the initiator, see
        // detail::dijkstra_extended_send_timeout()), and whether a locality
        // it passed was black because one of its token sends had timed out
        // (\a send_timed_out, see dijkstra_send_timed_out_), so that the
        // initiator can grow that limit for its next probe.
        void dijkstra_termination(std::uint32_t initiating_locality_id,
            std::uint64_t probe, std::vector<std::uint32_t> const& ring,
            std::vector<std::uint64_t> observations,
            std::int64_t send_timeout_ms, bool dijkstra_token,
            bool send_timed_out);
#endif

        ///////////////////////////////////////////////////////////////////////
        // Each of the exposed functions needs to be encapsulated into an action
        // type, allowing to generate all require boilerplate code for threads,
        // serialization, etc.
        HPX_DEFINE_COMPONENT_ACTION(runtime_support, load_components)
        HPX_DEFINE_COMPONENT_ACTION(runtime_support, call_startup_functions)
        HPX_DEFINE_COMPONENT_ACTION(runtime_support, call_shutdown_functions)
        HPX_DEFINE_COMPONENT_ACTION(runtime_support, shutdown)
        HPX_DEFINE_COMPONENT_ACTION(runtime_support, shutdown_all)
        HPX_DEFINE_COMPONENT_ACTION(runtime_support, abort_suspended_threads)
        HPX_DEFINE_COMPONENT_ACTION(
            runtime_support, terminate_act, terminate_action)
        HPX_DEFINE_COMPONENT_ACTION(
            runtime_support, terminate_all_act, terminate_all_action)

        // even if this is not a short/minimal action, we still execute it
        // directly to avoid a deadlock condition inside the thread manager
        // waiting for this thread to finish, which waits for the thread
        // manager to exit
        HPX_DEFINE_COMPONENT_DIRECT_ACTION(runtime_support, get_config)

        HPX_DEFINE_COMPONENT_ACTION(runtime_support, garbage_collect)
        HPX_DEFINE_COMPONENT_ACTION(runtime_support, create_performance_counter)
        HPX_DEFINE_COMPONENT_ACTION(
            runtime_support, remove_from_connection_cache)
        HPX_DEFINE_COMPONENT_ACTION(
            runtime_support, finish_calls_to_leaving_locality)

#if defined(HPX_HAVE_NETWORKING)
        HPX_DEFINE_COMPONENT_ACTION(runtime_support, dijkstra_termination)
#endif

        ///////////////////////////////////////////////////////////////////////
        /// \brief Start the runtime_support component
        void run();

        /// \brief Wait for the runtime_support component to notify the calling
        ///        thread.
        ///
        /// This function will be called from the main thread, causing it to
        /// block while the HPX functionality is executed. The main thread will
        /// block until the shutdown_action is executed, which in turn notifies
        /// all waiting threads.
        void wait();

        /// \brief Notify all waiting (blocking) threads allowing the system to
        ///        be properly stopped.
        ///
        /// \note      This function can be called from any thread.
        void stop(double timeout, hpx::id_type const& respond_to,
            bool remove_from_remote_caches, bool force_disconnect);

        /// \brief Remove the given locality from this locality's runtime
        ///        support component.
        ///
        /// \param locality  The locality to be removed.
        /// \param notify_timeout  How long to wait for that locality to
        ///                  acknowledge its shutdown, in seconds. Negative: a
        ///                  few seconds, the default of hpx::force_disconnect().
        /// \param ec        Used to hold error code value originating from
        ///                  the AGAS operations invoked by this function.
        ///
        /// \note This function must be called locally only; it is not
        ///       exposed as a component action.
        bool remove_locality(hpx::id_type const& locality,
            double notify_timeout, error_code& ec = hpx::throws);
        void stopped();
        void notify_waiting_main();

        bool was_stopped() const
        {
            return stop_called_;
        }

        /// Returns whether the shutdown of all localities has been started
        /// (on the root locality only).
        bool is_shutting_down() const noexcept
        {
            return shutdown_all_invoked_.load();
        }

        void add_pre_startup_function(startup_function_type f);
        void add_startup_function(startup_function_type f);
        void add_pre_shutdown_function(shutdown_function_type f);
        void add_shutdown_function(shutdown_function_type f);

        /// \brief Broadcast a request to remove the given locality from the
        ///        connection caches of all remote, non-console localities.
        ///
        /// \param locality      The locality to remove from the remote
        ///                      connection caches.
        /// \param endpoints     The endpoints of \a locality: the connection
        ///                      caches are keyed by them.
        /// \param skip_current  If true, omits the locality identified by
        ///                      \a locality from this broadcast (that locality
        ///                      will not receive a removal request for itself).
        /// \param forced        Whether the locality is removed with
        ///                      hpx::force_disconnect (instead of leaving).
        static void remove_locality_from_connection_cache(
            hpx::naming::gid_type const& locality,
            parcelset::endpoints_type const& endpoints,
            bool skip_current = false, bool forced = false);

        /// \brief Check the settings of this locality's termination
        ///        detection, i.e. hpx.termination_detection.send_timeout.
        ///
        /// The setting is the time limit the termination detection starts
        /// with for handing its token to another locality. It is optional:
        /// if it is not set (empty), the limit starts at
        /// hpx.agas.rpc_timeout / 16 instead. Either way, the limit doubles
        /// after every probe in which a token send timed out, up to
        /// hpx.agas.rpc_timeout (or the starting value, if that is larger),
        /// and goes back to the starting value after two probes in a row
        /// without one (see detail::dijkstra_extended_send_timeout() and
        /// detail::dijkstra_count_send_timeouts()).
        ///
        /// The settings are used only when the application shuts down, after
        /// the root locality has committed to the shutdown already: an
        /// invalid value found then would leave the shutdown unfinished. The
        /// runtime calls this when it starts instead (see pre_main()).
        ///
        /// \throws hpx::exception with hpx::error::bad_parameter if a setting
        ///         is invalid.
        static void check_termination_detection_settings();

        /// \brief Remove the given locality from the console's connection
        ///        cache.
        ///
        /// \param locality   The locality to remove from the console's
        ///                   connection cache.
        /// \param endpoints  The endpoints of \a locality: the connection
        ///                   caches are keyed by them.
        /// \param forced     Whether the locality is removed with
        ///                   hpx::force_disconnect (instead of leaving).
        static void remove_locality_from_console_connection_cache(
            hpx::naming::gid_type const& locality,
            parcelset::endpoints_type const& endpoints, bool forced = false);

#if defined(HPX_HAVE_NETWORKING)
        ///////////////////////////////////////////////////////////////////////
        void register_message_handler(char const* message_handler_type,
            char const* action, error_code& ec);

        parcelset::policies::message_handler* create_message_handler(
            char const* message_handler_type, char const* action,
            parcelset::parcelport* pp, std::size_t num_messages,
            std::size_t interval, error_code& ec);
        serialization::binary_filter* create_binary_filter(
            char const* binary_filter_type, bool compress,
            serialization::binary_filter* next_filter, error_code& ec);

        // notify of message being sent
        void dijkstra_make_black();
#endif

        // the factory of a plugin loaded on this locality, see
        // hpx::get_plugin_factory
        std::shared_ptr<plugins::plugin_factory_base> get_plugin_factory(
            std::string const& name, error_code& ec);

    protected:
        // Load all components from the ini files found in the configuration
        int load_components(util::section& ini, naming::gid_type const& prefix,
            agas::addressing_service& agas_client,
            hpx::program_options::options_description& options,
            std::set<std::string>& startup_handled);

#if !defined(HPX_HAVE_STATIC_LINKING)
        bool load_component(hpx::util::plugin::dll& d, util::section& ini,
            std::string const& instance, std::string const& component,
            filesystem::path const& lib, naming::gid_type const& prefix,
            agas::addressing_service& agas_client, bool isdefault,
            bool isenabled, hpx::program_options::options_description& options,
            std::set<std::string>& startup_handled);
        bool load_component_dynamic(util::section& ini,
            std::string const& instance, std::string const& component,
            filesystem::path lib, naming::gid_type const& prefix,
            agas::addressing_service& agas_client, bool isdefault,
            bool isenabled, hpx::program_options::options_description& options,
            std::set<std::string>& startup_handled);

        bool load_startup_shutdown_functions(
            hpx::util::plugin::dll& d, error_code& ec);
        bool load_commandline_options(hpx::util::plugin::dll& d,
            hpx::program_options::options_description& options, error_code& ec);
#endif

        bool load_component_static(util::section& ini,
            std::string const& instance, std::string const& component,
            filesystem::path const& lib, naming::gid_type const& prefix,
            agas::addressing_service& agas_client, bool isdefault,
            bool isenabled, hpx::program_options::options_description& options,
            std::set<std::string>& startup_handled);
        bool load_startup_shutdown_functions_static(
            std::string const& mod, error_code& ec);
        bool load_commandline_options_static(std::string const& mod,
            hpx::program_options::options_description& options, error_code& ec);

        // Load all plugins from the ini files found in the configuration
        bool load_plugins(util::section& ini,
            hpx::program_options::options_description& options,
            std::set<std::string>& startup_handled);

#if !defined(HPX_HAVE_STATIC_LINKING)
        bool load_plugin(hpx::util::plugin::dll& d, util::section& ini,
            std::string const& instance, std::string const& component,
            filesystem::path const& lib, bool isenabled,
            hpx::program_options::options_description& options,
            std::set<std::string>& startup_handled);
        bool load_plugin_dynamic(util::section& ini,
            std::string const& instance, std::string const& component,
            filesystem::path lib, bool isenabled,
            hpx::program_options::options_description& options,
            std::set<std::string>& startup_handled);
#endif

        bool load_plugin_static(util::section& ini, std::string const& instance,
            std::string const& plugin, bool isenabled,
            hpx::program_options::options_description& options,
            std::set<std::string>& startup_handled);

        // Runs termination detection over all localities that exist at the
        // time; the ring of localities is built anew for every probe (see
        // detail::dijkstra_make_ring()). Returns the number of probes.
        std::size_t dijkstra_termination_detection();

#if defined(HPX_HAVE_NETWORKING)
        // Hands the token to the given locality, waiting at most
        // \a send_timeout for the send to complete. Reports a send that
        // didn't complete in time as detail::dijkstra_send_result::timed_out.
        detail::dijkstra_send_result send_dijkstra_termination_token(
            std::uint32_t target_locality_id,
            std::uint32_t initiating_locality_id, std::uint64_t probe,
            std::vector<std::uint32_t> const& ring,
            std::vector<std::uint64_t> observations,
            std::chrono::milliseconds send_timeout, bool dijkstra_token,
            bool send_timed_out);

#if defined(HPX_HAVE_FORCE_DISCONNECT)
        // Asks the localities in \a ring that connected late whether they can
        // still be reached, waiting at most \a timeout, and removes those that
        // refuse parcels now and are in \a suspects, i.e. did so the previous
        // time as well. On return, \a suspects holds those that refuse them
        // now. Call this on the console only, it is the one that can remove
        // localities.
        void remove_lost_localities(std::vector<std::uint32_t> const& ring,
            std::vector<std::uint32_t>& suspects,
            std::chrono::milliseconds timeout);
#endif
#endif

    private:
        std::mutex mtx_;
        std::condition_variable wait_condition_;
        std::condition_variable stop_condition_;
        bool stop_called_;
        bool stop_done_;
        bool stop_outcome_known_;
        bool terminated_;

        // The failure of the first stop(), kept for later callers that ask
        // this locality to stop again (see stop()).
        std::exception_ptr stop_failure_;

        // Callers of stop() that arrived while the first call was still
        // running. They are answered once the outcome of that call is known.
        std::vector<hpx::id_type> pending_stop_replies_;

        // Set (under mtx_) once another locality has removed this one with
        // hpx::force_disconnect(), see shutdown(). stop() then stops this
        // locality as removed, whichever path calls it first.
        bool force_disconnected_;

        std::thread::id main_thread_id_;
        std::atomic<bool> shutdown_all_invoked_;

        // This locality leaves by itself, and none of its threads waits for a
        // call anymore, see finish_calls_to_leaving_locality()
        std::atomic<bool> leaving_{false};

        // Waits until no other locality has a call to this one on its way
        void tell_others_of_leaving();

        // The shutdown after an error (see shutdown_all_after_error()), as
        // far as this locality knows it. Guarded by error_shutdown_mtx_,
        // which is held while threads are aborted (that doesn't suspend), so
        // that no early abort round runs once the shutdown functions have
        // started.
        struct error_shutdown_state
        {
            bool failed = false;     // the application has failed
            bool aborted = false;    // suspended threads have been aborted
            bool shutdown_functions_started = false;
        };

        hpx::spinlock error_shutdown_mtx_;
        error_shutdown_state error_shutdown_;

        // Record the failure of the application, if \a requested_by is the
        // root locality (otherwise ignore it and return false).
        bool enter_error_shutdown(std::uint32_t requested_by);
        bool application_failed();

        // The steps of shutdown_all() after an error.
        void shutdown_all_after_error(
            double timeout, bool shutdown_functions_done);
        void shutdown_other_localities(double timeout);

        // Abort the suspended threads of this locality in rounds until all
        // threads have ended or the deadline (if \a use_timeout) has passed,
        // at least once. \a before_shutdown_functions: only as long as the
        // shutdown functions haven't started on this locality.
        void abort_suspended_threads_until(bool use_timeout,
            std::chrono::steady_clock::time_point deadline,
            bool before_shutdown_functions);
        void abort_suspended_threads_and_wait(double timeout);
        bool abort_suspended_threads_once(bool before_shutdown_functions);
        void flush_agas_reference_counts(
            std::chrono::steady_clock::duration limit);

#if defined(HPX_HAVE_NETWORKING)
        using dijkstra_mtx_type = hpx::spinlock;
        dijkstra_mtx_type dijkstra_mtx_;

        // On the initiator: fulfilled by the token of the awaited probe (see
        // dijkstra_awaited_probe_) once it comes back. Replaced for every
        // probe, guarded by dijkstra_mtx_.
        hpx::promise<void> dijkstra_token_arrived_;

        std::atomic<bool> dijkstra_color_;    // false: white, true: black

        // The number of the last probe this locality initiated. Probe numbers
        // start at 1 and are never reused, across all termination detection
        // rounds of this locality.
        std::uint64_t dijkstra_last_initiated_probe_ = 0;

        // On the initiator: the number of the probe whose token is awaited,
        // 0 if none is. The first token of that probe to arrive resets it to
        // 0, any later one (a duplicate) and any token of an earlier probe is
        // dropped. The initiator resets it to 0 as well when it gives up
        // waiting for the token. Guarded by dijkstra_mtx_, together with the
        // promise the token fulfills (dijkstra_token_arrived_).
        std::uint64_t dijkstra_awaited_probe_ = 0;

        // On the initiator, observations from the last accepted return. On
        // workers, the generation advanced when a token samples black.
        // Guarded by dijkstra_mtx_.
        std::vector<std::uint32_t> dijkstra_confirmed_ring_;
        std::vector<std::uint64_t> dijkstra_confirmed_activity_;
        detail::dijkstra_worker_activity dijkstra_worker_activity_;

        // On the other localities: the highest probe number whose token this
        // locality has forwarded. A token whose probe number is not higher is
        // a duplicate or belongs to an earlier probe, and is dropped.
        std::atomic<std::uint64_t> dijkstra_forwarded_probe_ = 0;

        // Whether this locality is black (see dijkstra_color_) because one
        // of its token sends timed out. It goes along with the color: it is
        // taken together with it when the token is handed on, and reported
        // with the token then (see send_dijkstra_termination_token()). A
        // timed-out send makes the probe it belongs to unsuccessful, and,
        // through the color it leaves behind, the next probe that passes
        // this locality as well, even if that probe's sends complete in
        // time. The report keeps the initiator from taking such a probe for
        // one without a timed-out send (see
        // detail::dijkstra_count_send_timeouts()).
        //
        // On the initiator, it also records that the token of the awaited
        // probe came back with such a report; the initiator clears it at the
        // start of every probe, along with its color.
        std::atomic<bool> dijkstra_send_timed_out_ = false;
#endif

        plugin_map_mutex_type p_mtx_;

        plugin_map_type plugins_;
        modules_map_type& modules_;
        static_modules_type static_modules_;

        hpx::spinlock globals_mtx_;
        std::list<startup_function_type> pre_startup_functions_;
        std::list<startup_function_type> startup_functions_;
        std::list<shutdown_function_type> pre_shutdown_functions_;
        std::list<shutdown_function_type> shutdown_functions_;

        // Progress of running the two shutdown function lists, see
        // call_shutdown_functions(). Whoever moves it from the state before
        // a phase to that phase's 'running' state owns the phase and runs its
        // list, everybody else waits for the phase's 'done' state. A state
        // machine instead of a lock held while running the lists: the
        // callbacks may suspend, and the callers are HPX threads of
        // independent shutdown paths.
        enum class shutdown_sequence_state : std::uint8_t
        {
            none,
            pre_shutdown_running,
            pre_shutdown_done,
            shutdown_running,
            shutdown_done
        };
        std::atomic<shutdown_sequence_state> shutdown_sequence_;

        void run_shutdown_phase(bool pre_shutdown);
    };

    ///////////////////////////////////////////////////////////////////////////
    // Functions wrapped by create_component actions below
    // Stubbed out only in a device compilation pass. nvcc defines __NVCC__ in
    // its host pass as well: a .cu file creating a component on another
    // locality instantiated the stub on the target, which silently returned
    // an invalid id.
#if defined(HPX_COMPUTE_DEVICE_CODE)
    template <typename Component>
    naming::gid_type runtime_support::create_component()
    {
        HPX_ASSERT(false);
        return naming::gid_type();
    }

    template <typename Component, typename T, typename... Ts>
    naming::gid_type runtime_support::create_component(T v, Ts... vs)
    {
        HPX_ASSERT(false);
        return naming::gid_type();
    }
#else
    template <typename Component>
    naming::gid_type runtime_support::create_component()
    {
        components::component_type const type =
            components::get_component_type<typename Component::wrapped_type>();

        using wrapping_type = Component::wrapping_type;
        naming::gid_type id = create<wrapping_type>();
        LRT_(info).format("successfully created component {} of type: {}", id,
            components::get_component_type_name(type));

        return id;
    }

    template <typename Component, typename T, typename... Ts>
    naming::gid_type runtime_support::create_component(T v, Ts... vs)
    {
        components::component_type const type =
            components::get_component_type<typename Component::wrapped_type>();

        using wrapping_type = Component::wrapping_type;
        // Note, T and Ts can't be (non-const) references, and parameters
        // should be moved to allow for move-only constructor argument
        // types.
        naming::gid_type id =
            create<wrapping_type>(HPX_MOVE(v), HPX_MOVE(vs)...);

        LRT_(info).format("successfully created component {} of type: {}", id,
            components::get_component_type_name(type));

        return id;
    }
#endif

    template <typename Component, typename... Ts>
    std::vector<naming::gid_type> runtime_support::bulk_create_component(
        std::size_t count, Ts... vs)
    {
        components::component_type const type =
            components::get_component_type<typename Component::wrapped_type>();

        std::vector<naming::gid_type> ids;
        ids.reserve(count);

        using wrapping_type = Component::wrapping_type;
        for (std::size_t i = 0; i != count; ++i)
        {
            ids.push_back(create<wrapping_type>(vs...));
        }

        LRT_(info).format("successfully created {} component(s) of type: {}",
            count, components::get_component_type_name(type));

        return ids;
    }

    namespace detail {

        template <typename Component, typename... Ts>
        std::vector<naming::gid_type> bulk_create_component_with_count_helper(
            std::size_t count, std::size_t first, Ts... vs)
        {
            components::component_type const type =
                components::get_component_type<
                    typename Component::wrapped_type>();

            std::vector<naming::gid_type> ids;
            ids.reserve(count);

            using wrapping_type = Component::wrapping_type;
            for (std::size_t i = 0; i != count; ++i)
            {
                ids.push_back(create<wrapping_type>(first + i, vs...));
            }

            LRT_(info).format(
                "successfully created {} component(s) of type: {}", count,
                components::get_component_type_name(type));

            return ids;
        }
    }    // namespace detail

    template <typename Component, typename... Ts>
    std::vector<naming::gid_type>
    runtime_support::bulk_create_component_with_count(
        std::size_t count, Ts... vs)
    {
        return detail::bulk_create_component_with_count_helper<Component>(
            count, HPX_MOVE(vs)...);
    }

    template <typename Component>
    naming::gid_type runtime_support::copy_create_component(
        std::shared_ptr<Component> const& p, bool local_op)
    {
        components::component_type const type =
            components::get_component_type<typename Component::wrapped_type>();

        using wrapping_type = Component::wrapping_type;
        naming::gid_type id;

        if (!local_op)
        {
            id = create<wrapping_type>(HPX_MOVE(*p));
        }
        else
        {
            id = create<wrapping_type>(*p);
        }

        LRT_(info).format("successfully created component {} of type: {}", id,
            components::get_component_type_name(type));

        return id;
    }

    ///////////////////////////////////////////////////////////////////////////
    // This is executed on the locality the object is migrated to (step 3b of
    // the migration, see migrate_component.hpp). It creates the new instance
    // and returns its address (see create_migrated_here). The id is not
    // rebound to it here: the locality managing the id does that once it has
    // learnt about the success, which commits the migration.
    template <typename Component>
    naming::address runtime_support::migrate_component_to_here(
        std::shared_ptr<Component> const& p, hpx::id_type to_migrate)
    {
        // The credits of to_migrate are given back once it goes out of
        // scope: unlike before, the id is not returned to the caller anymore
        // (which used to take over the credits).
        return create_migrated_here(p, to_migrate.get_gid());
    }

    // This is executed on the locality a named_target_distribution_policy
    // creates an object on (the target). The object's id was allocated by the
    // locality that manages it (the home), from the home's range, so that the
    // name outlives the target: an object that supports migration can be
    // moved off the target or parked before the target leaves, and keeps its
    // name. The instance is given that id, but the id is not bound to it
    // here. The home binds it to the address returned from here, as it does
    // when it commits a migration, and destroys the instance should the bind
    // fail (see named_target_distribution_policy::create).
    //
    // server::create_migrated does exactly what is needed: it constructs the
    // component from the given arguments and assigns it an id without
    // binding it. The instance is a new one, it was not migrated, so
    // on_migrated() is not called.
#if defined(HPX_COMPUTE_DEVICE_CODE)
    template <typename Component, typename... Ts>
    naming::address runtime_support::create_named_component(
        naming::gid_type const&, Ts...)
    {
        HPX_ASSERT(false);
        return {};
    }
#else
    template <typename Component, typename... Ts>
    naming::address runtime_support::create_named_component(
        naming::gid_type const& id, Ts... vs)
    {
        static_assert(Component::supports_migration(),
            "a named object must support migration: its name is managed by "
            "another locality than the one it lives on");

        using wrapping_type = Component::wrapping_type;
        typename wrapping_type::derived_type* new_instance = nullptr;

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // Keep the object pending until its home has bound its id: if the
        // home is lost before, nobody else could delete it.
        auto const pending = start_named_component(id);
        naming::gid_type created;
        try
        {
            created = create_migrated<wrapping_type>(
                id, reinterpret_cast<void**>(&new_instance), HPX_MOVE(vs)...);
        }
        catch (...)
        {
            abort_named_component(pending);
            throw;
        }
#else
        // Note, Ts can't be (non-const) references, and parameters are moved
        // to allow for move-only constructor argument types.
        naming::gid_type const created = create_migrated<wrapping_type>(
            id, reinterpret_cast<void**>(&new_instance), HPX_MOVE(vs)...);
#endif

        // create_migrated either returns the given id or throws
        HPX_ASSERT(created == id && new_instance != nullptr);
        HPX_UNUSED(created);

        LRT_(info).format(
            "successfully created component {} of type: {}, its name is "
            "managed by locality {}",
            id,
            components::get_component_type_name(components::get_component_type<
                typename Component::wrapped_type>()),
            naming::get_locality_id_from_gid(id));

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        return add_named_component(
            pending, new_instance->get_current_address());
#else
        return new_instance->get_current_address();
#endif
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // Runs the home side of creating a named object on behalf of another
    // locality: the id is allocated from this locality's range and bound here,
    // so this locality manages the object's name from then on.
#if defined(HPX_COMPUTE_DEVICE_CODE)
    template <typename Component, typename... Ts>
    hpx::future<hpx::id_type> runtime_support::create_named_component_at_home(
        hpx::id_type const&, hpx::id_type const&, Ts...)
    {
        HPX_ASSERT(false);
        return {};
    }
#else
    template <typename Component, typename... Ts>
    hpx::future<hpx::id_type> runtime_support::create_named_component_at_home(
        hpx::id_type const& target, hpx::id_type const& caller, Ts... vs)
    {
        // The returned future is sent back to the caller once it is ready,
        // together with the credits of the new id: the caller's id_type then
        // owns the object, this locality keeps none of its references.
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // If the caller is lost before it gets the id, nobody would release
        // the object: drop the id here instead, which deletes the object.
        auto watch = watch_locality(caller);
        return components::create_named_async<Component>(
            target, HPX_MOVE(vs)...)
            .then(hpx::launch::sync,
                [watch = HPX_MOVE(watch)](
                    hpx::future<hpx::id_type>&& f) -> hpx::id_type {
                    bool const lost = was_lost(watch);
                    hpx::id_type id = f.get();
                    if (lost)
                    {
                        id = hpx::invalid_id;
                        HPX_THROW_EXCEPTION(
                            hpx::error::locality_was_disconnected,
                            "runtime_support::create_named_component_at_home",
                            "the locality the object was created for was "
                            "lost");
                    }
                    return id;
                });
#else
        HPX_UNUSED(caller);
        return components::create_named_async<Component>(
            target, HPX_MOVE(vs)...);
#endif
    }
#endif
}    // namespace hpx::components::server

#include <hpx/config/warnings_suffix.hpp>

HPX_ACTION_USES_LARGE_STACK(
    hpx::components::server::runtime_support::load_components_action)
HPX_ACTION_USES_MEDIUM_STACK(
    hpx::components::server::runtime_support::call_startup_functions_action)
HPX_ACTION_USES_MEDIUM_STACK(
    hpx::components::server::runtime_support::call_shutdown_functions_action)
HPX_ACTION_USES_MEDIUM_STACK(
    hpx::components::server::runtime_support::shutdown_action)
HPX_ACTION_USES_MEDIUM_STACK(
    hpx::components::server::runtime_support::shutdown_all_action)
HPX_ACTION_USES_MEDIUM_STACK(
    hpx::components::server::runtime_support::abort_suspended_threads_action)
HPX_ACTION_USES_MEDIUM_STACK(
    hpx::components::server::runtime_support::create_performance_counter_action)
#if defined(HPX_HAVE_NETWORKING)
HPX_ACTION_USES_MEDIUM_STACK(
    hpx::components::server::runtime_support::dijkstra_termination_action)
#endif

HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::load_components_action,
    load_components_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::call_startup_functions_action,
    call_startup_functions_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::call_shutdown_functions_action,
    call_shutdown_functions_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::shutdown_action, shutdown_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::shutdown_all_action,
    shutdown_all_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::abort_suspended_threads_action,
    abort_suspended_threads_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::terminate_action,
    terminate_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::terminate_all_action,
    terminate_all_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::get_config_action,
    get_config_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::garbage_collect_action,
    garbage_collect_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::create_performance_counter_action,
    create_performance_counter_action)
HPX_REGISTER_ACTION_DECLARATION(hpx::components::server::runtime_support::
                                    remove_from_connection_cache_action,
    remove_from_connection_cache_action)
HPX_REGISTER_ACTION_DECLARATION(hpx::components::server::runtime_support::
                                    finish_calls_to_leaving_locality_action,
    finish_calls_to_leaving_locality_action)
#if defined(HPX_HAVE_NETWORKING)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::runtime_support::dijkstra_termination_action,
    dijkstra_termination_action)
#endif

namespace hpx::components::server {

    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    struct create_component_action
      : ::hpx::actions::action<naming::gid_type (runtime_support::*)(Ts...),
            &runtime_support::create_component<Component, Ts...>,
            create_component_action<Component, Ts...>>
    {
    };

    template <typename Component>
    struct create_component_action<Component>
      : ::hpx::actions::action<naming::gid_type (runtime_support::*)(),
            &runtime_support::create_component<Component>,
            create_component_action<Component>>
    {
    };

    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    struct create_component_direct_action
      : ::hpx::actions::direct_action<naming::gid_type (runtime_support::*)(
                                          Ts...),
            &runtime_support::create_component<Component, Ts...>,
            create_component_direct_action<Component, Ts...>>
    {
    };

    template <typename Component>
    struct create_component_direct_action<Component>
      : ::hpx::actions::direct_action<naming::gid_type (runtime_support::*)(),
            &runtime_support::create_component<Component>,
            create_component_direct_action<Component>>
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <bool WithCount, typename Component, typename... Ts>
    struct bulk_create_component_action
      : ::hpx::actions::action<std::vector<naming::gid_type> (
                                   runtime_support::*)(std::size_t, Ts...),
            &runtime_support::bulk_create_component<Component, Ts...>,
            bulk_create_component_action<WithCount, Component, Ts...>>
    {
    };

    template <typename Component, typename... Ts>
    struct bulk_create_component_action<true, Component, Ts...>
      : ::hpx::actions::action<std::vector<naming::gid_type> (
                                   runtime_support::*)(std::size_t, Ts...),
            &runtime_support::bulk_create_component_with_count<Component,
                Ts...>,
            bulk_create_component_action<true, Component, Ts...>>
    {
    };

    HPX_CXX_EXPORT template <bool WithCount, typename Component, typename... Ts>
    struct bulk_create_component_direct_action
      : ::hpx::actions::direct_action<std::vector<naming::gid_type> (
                                          runtime_support::*)(
                                          std::size_t, Ts...),
            &runtime_support::bulk_create_component<Component, Ts...>,
            bulk_create_component_direct_action<WithCount, Component, Ts...>>
    {
    };

    template <typename Component, typename... Ts>
    struct bulk_create_component_direct_action<true, Component, Ts...>
      : ::hpx::actions::direct_action<std::vector<naming::gid_type> (
                                          runtime_support::*)(
                                          std::size_t, Ts...),
            &runtime_support::bulk_create_component_with_count<Component,
                Ts...>,
            bulk_create_component_direct_action<true, Component, Ts...>>
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Component>
    struct copy_create_component_action
      : ::hpx::actions::action<naming::gid_type (runtime_support::*)(
                                   std::shared_ptr<Component> const&, bool),
            &runtime_support::copy_create_component<Component>,
            copy_create_component_action<Component>>
    {
    };

    HPX_CXX_EXPORT template <typename Component>
    struct migrate_component_here_action
      : ::hpx::actions::action<naming::address (runtime_support::*)(
                                   std::shared_ptr<Component> const&,
                                   hpx::id_type),
            &runtime_support::migrate_component_to_here<Component>,
            migrate_component_here_action<Component>>
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // Creates an object on the target of a named_target_distribution_policy,
    // with the id its home allocated (see create_named_component)
    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    struct create_named_component_action
      : ::hpx::actions::action<naming::address (runtime_support::*)(
                                   naming::gid_type const&, Ts...),
            &runtime_support::create_named_component<Component, Ts...>,
            create_named_component_action<Component, Ts...>>
    {
    };

    // Runs the home side of creating a named object, on the home given to a
    // named_target_distribution_policy (see create_named_component_at_home)
    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    struct create_named_component_at_home_action
      : ::hpx::actions::action<hpx::future<hpx::id_type> (runtime_support::*)(
                                   hpx::id_type const&, hpx::id_type const&,
                                   Ts...),
            &runtime_support::create_named_component_at_home<Component, Ts...>,
            create_named_component_at_home_action<Component, Ts...>>
    {
    };

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    // Tells the target of a named_target_distribution_policy whether the home
    // has bound the id of the object (see confirm_named_component)
    HPX_CXX_EXPORT template <typename Component>
    struct confirm_named_component_action
      : ::hpx::actions::action<bool (runtime_support::*)(
                                   naming::gid_type const&, bool),
            &runtime_support::confirm_named_component,
            confirm_named_component_action<Component>>
    {
    };
#endif
}    // namespace hpx::components::server

///////////////////////////////////////////////////////////////////////////
// Termination detection does not make this locality black
namespace hpx::traits {

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
    template <>
    struct action_does_termination_detection<
        hpx::components::server::runtime_support::dijkstra_termination_action>
    {
        static constexpr bool call() noexcept
        {
            return true;
        }
    };
#endif

    // runtime_support is a (hand-rolled) component
    template <>
    struct is_component<hpx::components::server::runtime_support>
      : std::true_type
    {
    };
}    // namespace hpx::traits
