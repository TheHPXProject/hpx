//  Copyright (c)      2014 Thomas Heller
//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/cache.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threadmanager.hpp>
#include <hpx/modules/timing.hpp>

#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/parcelset/parcelset_fwd.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset {

    /// The \a parcelhandler is the representation of the parcelset inside a
    /// locality. It is built on top of a single parcelport. Several
    /// parcel-handlers may be connected to a single parcelport.
    HPX_CXX_EXPORT class HPX_EXPORT parcelhandler
    {
    public:
        parcelhandler(parcelhandler const&) = delete;
        parcelhandler(parcelhandler&&) = delete;
        parcelhandler& operator=(parcelhandler const&) = delete;
        parcelhandler& operator=(parcelhandler&&) = delete;

    private:
        // make sure the parcel has been properly initialized, returns whether
        // the parcel was given a new id
        static bool init_parcel(parcel& p);

        using mutex_type = hpx::spinlock;

    public:
        using handler_key_type = std::pair<locality, std::string>;

        // Allows to look up a handler without creating a handler_key_type,
        // which would allocate memory for the locality and for the name.
        struct handler_key_less
        {
            using is_transparent = void;

            template <typename Key1, typename Key2>
            bool operator()(Key1 const& lhs, Key2 const& rhs) const
            {
                if (lhs.first < rhs.first)
                    return true;
                if (rhs.first < lhs.first)
                    return false;
                return std::string_view(lhs.second) <
                    std::string_view(rhs.second);
            }
        };

        using message_handler_map = std::map<handler_key_type,
            std::shared_ptr<policies::message_handler>, handler_key_less>;

        using read_handler_type = parcelport::read_handler_type;
        using write_handler_type = parcelport::write_handler_type;

        /// Construct a new \a parcelhandler.
        explicit parcelhandler(util::runtime_configuration const& cfg);

        ~parcelhandler();

        void set_notification_policies(util::runtime_configuration const& cfg,
            threads::threadmanager* tm,
            threads::policies::callback_notifier const& notifier);

        std::shared_ptr<parcelport> get_bootstrap_parcelport() const;

        void initialize();

        /// Called on each OS thread the runtime starts, before it runs any
        /// work; forwards to all parcelports (parcelport::on_start_thread).
        void on_start_thread(std::size_t local_thread_num,
            std::size_t global_thread_num, char const* pool_name,
            char const* postfix) const;

        void flush_parcels() const;

        /// \brief Stop all parcel ports associated with this parcelhandler
        void stop(bool blocking = true);

        /// \brief do background work in the parcel layer
        ///
        /// \returns Whether any work has been performed
        bool do_background_work(std::size_t num_thread = 0,
            bool stop_buffering = false,
            parcelport_background_mode mode = parcelport_background_mode::all);

        /// Return the list of all remote localities supporting the given
        /// component type
        ///
        /// \param locality_ids [in/out] The reference to a vector of id_types
        ///                 filled by the function.
        /// \param type     [in] The type of the component which needs to exist
        ///                 on the returned localities.
        /// \param ec       [in/out]
        ///
        /// \returns The function returns \a true if there is at least one
        ///          remote locality known by AGAS
        ///          (!prefixes.empty()).
        static bool get_raw_remote_localities(
            std::vector<naming::gid_type>& locality_ids,
            components::component_type type = to_int(
                hpx::components::component_enum_type::invalid),
            error_code& ec = throws);

        /// Return the list of all localities supporting the given
        /// component type
        ///
        /// \param locality_ids [in/out] The reference to a vector of id_types
        ///                 filled by the function.
        /// \param type     [in] The type of the component which needs to exist
        ///                 on the returned localities.
        /// \param ec       [in/out]
        ///
        /// \returns The function returns \a true if there is at least one
        ///          locality known by AGAS
        ///          (!prefixes.empty()).
        static bool get_raw_localities(
            std::vector<naming::gid_type>& locality_ids,
            components::component_type type, error_code& ec = throws);

        /// A parcel is submitted for transport at the source locality site to
        /// the parcel set of the locality with the put-parcel command
        ///
        /// \note The function \a sync_put_parcel() is synchronous, it blocks
        ///       until the parcel has been sent by the underlying \a
        ///       parcelport. If sending fails and the installed parcel write
        ///       handler doesn't handle the error, it is thrown.
        ///
        /// \param p        [in, out] A reference to the parcel to send. The
        ///                 function does not return before the parcel has been
        ///                 transmitted. The parcel \a p will be modified in
        ///                 place, as it will get set the resolved destination
        ///                 address and parcel id (if not already set).
        void sync_put_parcel(parcel p);

        /// A parcel is submitted for transport at the source locality site to
        /// the parcel set of the locality with the put-parcel command
        //
        /// \note The function \a put_parcel() is asynchronous, the provided
        /// function or function object gets invoked on completion of the send
        /// operation or on any error.
        ///
        /// \param p        [in, out] A reference to the parcel to send. The
        ///                 parcel \a p will be modified in place, as it will
        ///                 get set the resolved destination address and parcel
        ///                 id (if not already set).
        /// \param f        [in] A function object to be invoked on successful
        ///                 completion or on errors. The signature of this
        ///                 function object is expected to be:
        ///
        /// \code
        ///     void f (std::error_code const& err, std::size_t );
        /// \endcode
        ///
        ///                 where \a err is the status code of the operation and
        ///                       \a size is the number of successfully
        ///                              transferred bytes.
        ///
        /// \note This doesn't throw: any error, whether it happens before or
        ///       after the parcel is handed to a parcelport, is reported
        ///       through \a f, exactly once. An exception thrown by \a f is
        ///       reported (written to std::cerr, and logged).
        void put_parcel(parcel p, write_handler_type f) noexcept;

        /// This put_parcel() function overload is asynchronous, but no
        /// callback is provided by the user.
        ///
        /// \note   The function \a put_parcel() is asynchronous. It doesn't
        ///         throw: an error the installed parcel write handler doesn't
        ///         handle is reported (written to std::cerr, and logged).
        ///
        /// \param p        [in, out] A reference to the parcel to send. The
        ///                 parcel \a p will be modified in place, as it will
        ///                 get set the resolved destination address and parcel
        ///                 id (if not already set).
        void put_parcel(parcel p) noexcept;

        /// A parcel is submitted for transport at the source locality site to
        /// the parcel set of the locality with the put-parcel command
        //
        /// \note The function \a put_parcel() is asynchronous, the provided
        /// function or function object gets invoked on completion of the send
        /// operation or on any error.
        ///
        /// \param parcels   [in] The parcels to send.
        /// \param funcs     [in] The function objects to be invoked on
        ///                 successful completion or on errors. The signature
        ///                 of these function object are expected to be:
        ///
        /// \code
        ///     void f (std::error_code const& err, std::size_t );
        /// \endcode
        ///
        ///                 where \a err is the status code of the operation and
        ///                       \a size is the number of successfully
        ///                              transferred bytes.
        ///
        /// \note As put_parcel(), this doesn't throw: the handlers of the
        ///       parcels concerned get the error. \a parcels and \a funcs
        ///       must be of the same size.
        void put_parcels(std::vector<parcel> parcels,
            std::vector<write_handler_type> funcs) noexcept;

        /// This put_parcel() function overload is asynchronous, but no
        /// callback is provided by the user.
        ///
        /// \note   The function \a put_parcel() is asynchronous. As
        ///         put_parcel(parcel), it doesn't throw.
        ///
        /// \param parcels  [in, out] A reference to the parcel to send. The
        ///                 parcel \a p will be modified in place, as it will
        ///                 get set the resolved destination address and parcel
        ///                 id (if not already set).
        void put_parcels(std::vector<parcel> parcels) noexcept;

        /// \brief Factory function used in serialization to create a given
        /// locality endpoint, returns an empty locality if the given
        /// parcelport is not active
        locality create_locality(std::string const& name) const
        {
            parcelport const* pp = find_parcelport(name);
            return pp != nullptr ? pp->create_locality() : locality();
        }

        /// \brief return whether the given locality was disconnected
        bool locality_was_disconnected(std::uint32_t id) const;

        /// Return the name of this locality as retrieved from the active
        /// parcelport
        std::string get_locality_name() const;

        /// \brief Make sure the specified locality is not held by any
        /// connection caches anymore
        ///
        /// \param forced  Whether the locality was removed with
        ///                hpx::force_disconnect (instead of leaving).
        void remove_from_connection_cache(naming::gid_type const& gid,
            endpoints_type const& endpoints, bool forced = false);

        /// \brief Don't use cached addresses on the given locality anymore, it
        ///        is about to leave. Returns how many parcels were sent there
        ///        for objects that can be migrated.
        std::uint64_t stop_object_parcels(std::uint32_t locality_id);

        /// \brief Wait until this locality has received the given number of
        ///        these parcels from each of the localities. Gives up if none
        ///        of them has arrived for as long as the timeout, returns how
        ///        many are missing.
        std::uint64_t wait_for_object_parcels(
            std::map<std::uint32_t, std::uint64_t> const& expected,
            std::chrono::steady_clock::duration timeout);

        /// \brief Called for each of these parcels once it was handled
        void object_parcel_received(std::uint32_t source);

        /// \brief Tell that what a parcelport can reach has changed
        ///
        /// The parcelport a parcel to a locality goes through is chosen once:
        /// the first enabled one (by priority) whose can_connect accepts the
        /// locality's endpoint. The choice is kept for the locality until it
        /// is disconnected. A parcelport whose reach changes meanwhile calls
        /// this after each change, once for several of them is enough. An
        /// example is one whose peers come and go: a peer joins it later than
        /// it was first addressed, or it learns that a peer is gone before
        /// HPX does.
        ///
        /// For the next parcel the choice is made again
        /// - for the localities reached through \a pp whose endpoint its
        ///   can_connect doesn't accept anymore,
        /// - for all localities reached through a parcelport that comes after
        ///   \a pp, as \a pp may be preferred now. It finds the same
        ///   parcelport again if nothing has changed for them.
        ///
        /// The localities that \a pp doesn't reach anymore are reported as
        /// suspected (see detail::locality_suspected): they may have died.
        ///
        /// \param pp  The parcelport whose reach has changed. Its can_connect
        ///            is called with a lock held: it must neither suspend nor
        ///            call the parcelhandler.
        void reachability_changed(parcelport& pp);

        /// \brief Send parcels that a parcelport can't send anymore through
        ///        another one
        ///
        /// A parcelport that has lost its link to a locality hands over the
        /// parcels it still had queued for it. The locality may be alive, and
        /// reached by another parcelport. If none reaches it, or if HPX knows
        /// that it is gone (it was disconnected or fenced), the parcels
        /// complete with \a ec. If it is dead but HPX doesn't know that yet,
        /// they complete with the error of the other parcelport, as any
        /// parcel sent to it now.
        ///
        /// Nothing of the parcels may have been written: the locality would
        /// run their actions twice.
        ///
        /// This doesn't throw, suspend, or run any of the handlers inline if
        /// the parcels are sent, that happens on a thread of its own.
        ///
        /// \param from      The parcelport that had the parcels. Its
        ///                  can_connect doesn't accept the locality anymore.
        /// \param parcels   The parcels, all for the same locality.
        /// \param handlers  Their write handlers. Each one is called once, by
        ///                  the other parcelport or with \a ec.
        /// \param ec        The error the parcels complete with if they
        ///                  aren't sent.
        void resend_parcels(parcelport& from, std::vector<parcel>&& parcels,
            std::vector<write_handler_type>&& handlers,
            std::error_code const& ec) noexcept;

        /// \brief return the endpoints associated with this parcelhandler
        /// \returns all connection information for the enabled parcelports
        endpoints_type const& endpoints() const
        {
            return endpoints_;
        }

        /// \brief re-read the local endpoint of every enabled parcelport
        ///
        /// The endpoints are recorded when a parcelport is attached, which
        /// happens before it binds. A parcelport that is told to let the
        /// operating system choose its port only learns the real one at bind
        /// time, so the recorded endpoint has to be refreshed afterwards and
        /// before it is published to AGAS.
        void update_endpoints();

        void enable_alternative_parcelports()
        {
            use_alternative_parcelports_.store(true);
        }

        void disable_alternative_parcelports()
        {
            use_alternative_parcelports_.store(false);
        }

        /// \brief keep work that needs the thread manager until it runs
        ///
        /// The parcelports run before the thread manager does: the bootstrap
        /// parcelport is started while the runtime is constructed. What they
        /// receive until then and what needs a thread of its own can't be
        /// done yet. Received parcels whose actions need a thread are held
        /// here (see parcelset/detail/held_parcels.hpp), and so are the
        /// notifications the AGAS root sends to the localities that register
        /// while it starts (see agas::big_boot_barrier).
        ///
        /// If work is held, this calls \p make and keeps the function it
        /// returns, which is run by \a release_held. Otherwise it calls
        /// nothing, and the caller can do the work right away.
        ///
        /// \returns whether the work is held.
        bool hold_until_running(
            hpx::function_ref<hpx::move_only_function<void()>()> make);

        /// \brief whether work is held until the thread manager runs
        ///
        /// It is a hint only, \a hold_until_running decides. Once it returns
        /// false, the thread manager runs, and threads can be created.
        bool holds_until_running() const noexcept
        {
            // acquire: see held_work_
            return holding_.load(std::memory_order_acquire);
        }

        /// \brief run the work that was held until the thread manager runs
        ///
        /// The runtime calls this once its thread manager runs. It runs the
        /// held functions in the order they were held, and the work given to
        /// \a hold_until_running from now on isn't held anymore.
        void release_held();

        /// Return the reference to an existing io_service
        util::io_service_pool* get_thread_pool(char const* name) const;

        ///////////////////////////////////////////////////////////////////////
        /// \brief Return the message handler for the given action and
        ///        destination, create it if there is none yet.
        ///
        /// \note \a remove_handler and \a stop may drop the handler at any
        ///       time. The returned pointer keeps it alive while the caller
        ///       is using it.
        std::shared_ptr<policies::message_handler> get_message_handler(
            char const* action, char const* message_handler_type,
            std::size_t num_messages, std::size_t interval, locality const& loc,
            error_code& ec = throws);

        /// \brief Remove all message handlers registered for a given
        ///        destination locality.
        ///
        /// \param dest The destination locality whose handlers should be
        ///        removed.
        ///
        /// \note Every entry in the handler map keyed by \a dest is erased,
        ///       independent of action or message type. This operation is
        ///       synchronized via \c handlers_mtx_.
        void remove_handler(locality const& dest);

        ///////////////////////////////////////////////////////////////////////
        // Performance counter data

        // number of parcels routed
        std::int64_t get_parcel_routed_count(bool reset);

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        // number of parcels sent
        std::int64_t get_parcel_send_count(
            std::string const& pp_type, bool reset) const;

        // number of messages sent
        std::int64_t get_message_send_count(
            std::string const& pp_type, bool reset) const;

        // number of parcels received
        std::int64_t get_parcel_receive_count(
            std::string const& pp_type, bool reset) const;

        // number of messages received
        std::int64_t get_message_receive_count(
            std::string const& pp_type, bool reset) const;

        // the total time it took for all sends, from async_write to the
        // completion handler (nanoseconds)
        std::int64_t get_sending_time(
            std::string const& pp_type, bool reset) const;

        // the total time it took for all receives, from async_read to the
        // completion handler (nanoseconds)
        std::int64_t get_receiving_time(
            std::string const& pp_type, bool reset) const;

        // the total time it took for all sender-side serialization operations
        // (nanoseconds)
        std::int64_t get_sending_serialization_time(
            std::string const& pp_type, bool reset) const;

        // the total time it took for all receiver-side serialization
        // operations (nanoseconds)
        std::int64_t get_receiving_serialization_time(
            std::string const& pp_type, bool reset) const;

        // total data sent (bytes)
        std::int64_t get_data_sent(
            std::string const& pp_type, bool reset) const;

        // total data (uncompressed) sent (bytes)
        std::int64_t get_raw_data_sent(
            std::string const& pp_type, bool reset) const;

        // total data received (bytes)
        std::int64_t get_data_received(
            std::string const& pp_type, bool reset) const;

        // total data (uncompressed) received (bytes)
        std::int64_t get_raw_data_received(
            std::string const& pp_type, bool reset) const;

        std::int64_t get_buffer_allocate_time_sent(
            std::string const& pp_type, bool reset) const;

        std::int64_t get_buffer_allocate_time_received(
            std::string const& pp_type, bool reset) const;

        // total zero-copy chunks sent
        std::int64_t get_zchunks_send_count(
            std::string const& pp_type, bool reset) const;

        // total zero-copy chunks received
        std::int64_t get_zchunks_recv_count(
            std::string const& pp_type, bool reset) const;

        // the maximum number of zero-copy chunks per message sent
        std::int64_t get_zchunks_send_per_msg_count_max(
            std::string const& pp_type, bool reset) const;

        // the maximum number of zero-copy chunks per message received
        std::int64_t get_zchunks_recv_per_msg_count_max(
            std::string const& pp_type, bool reset) const;

        // the size of zero-copy chunks per message sent
        std::int64_t get_zchunks_send_size(
            std::string const& pp_type, bool reset) const;

        // the size of zero-copy chunks per message received
        std::int64_t get_zchunks_recv_size(
            std::string const& pp_type, bool reset) const;

        // the maximum size of zero-copy chunks per message sent
        std::int64_t get_zchunks_send_size_max(
            std::string const& pp_type, bool reset) const;

        // the maximum size of zero-copy chunks per message received
        std::int64_t get_zchunks_recv_size_max(
            std::string const& pp_type, bool reset) const;
#endif
#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
        // same as above, just separated data for each action
        // number of parcels sent
        std::int64_t get_action_parcel_send_count(std::string const& pp_type,
            std::string const& action, bool reset) const;

        // number of parcels received
        std::int64_t get_action_parcel_receive_count(std::string const& pp_type,
            std::string const& action, bool reset) const;

        // the total time it took for all sender-side serialization operations
        // (nanoseconds)
        std::int64_t get_action_sending_serialization_time(
            std::string const& pp_type, std::string const& action,
            bool reset) const;

        // the total time it took for all receiver-side serialization
        // operations (nanoseconds)
        std::int64_t get_action_receiving_serialization_time(
            std::string const& pp_type, std::string const& action,
            bool reset) const;

        // total data sent (bytes)
        std::int64_t get_action_data_sent(std::string const& pp_type,
            std::string const& action, bool reset) const;

        // total data received (bytes)
        std::int64_t get_action_data_received(std::string const& pp_type,
            std::string const& action, bool reset) const;
#endif

        //
        std::int64_t get_connection_cache_statistics(std::string const& pp_type,
            parcelport::connection_cache_statistics_type stat_type, bool) const;

        void list_parcelports(std::ostringstream& strm) const;
        static void list_parcelport(std::ostringstream& strm,
            std::string const& ppname, int priority, bool bootstrap);

        // The handler put_parcel and put_parcels give the parcelports: it runs
        // the installed parcel write handler, then f, and doesn't throw.
        write_handler_type make_write_handler(write_handler_type f);

        // These don't throw: every failure, before or after the parcel(s)
        // were handed on, reaches the handler(s), once.
        void put_parcel_impl(parcel&& p, write_handler_type&& f) noexcept;
        void put_parcels_impl(std::vector<parcel>&& parcels,
            std::vector<write_handler_type>&& handlers) noexcept;

        /// The parcelport to use for a locality, and its address there
        using destination_type =
            std::pair<std::shared_ptr<parcelport>, locality>;
        using destination_ptr = std::shared_ptr<destination_type const>;

        // Prepare a parcel for sending. Returns whether the address of its
        // destination could be resolved locally.
        bool initialize_parcel(parcel& p);

        // Hand the parcel to AGAS (its destination isn't resolved) or to the
        // message handler of its action, and return null. Otherwise return
        // the parcelport that has to send it: p and f (now with the
        // bookkeeping of a sent parcel) are still the caller's. If this
        // throws, the caller completes f, which is empty if it was taken.
        // destination is the parcelport chosen for the parcel's locality
        // already, if any.
        destination_ptr dispatch_parcel(parcel& p, write_handler_type& f,
            bool resolved_locally, destination_ptr destination = {});

        // put_parcels_impl without the rescheduling: throws only before it
        // takes the first parcel
        void put_parcels_resolved(std::vector<parcel>& parcels,
            std::vector<write_handler_type>& handlers);

        /// \brief Invoke the currently installed default write handler for a
        ///        completed parcel send operation.
        ///
        /// \param ec The error code (if any) reported for the completed send.
        /// \param p  The parcel that was sent.
        ///
        /// \return true if the error was handled by the installed default write
        ///         handler, false otherwise.
        bool invoke_write_handler(
            std::error_code const& ec, parcel const& p) const;

        /// \brief Invoke the given write handler unless it is the installed
        ///        default write handler.
        ///
        /// \param f  The write handler to invoke.
        /// \param ec The error code (if any) reported for the completed send.
        /// \param p  The parcel that was sent.
        /// \param handled Whether the installed parcel write handler has
        ///           handled the error \a ec stands for.
        ///
        /// \details The invocation of \a f is suppressed when it is empty
        ///          (no handler was given), or when it wraps a plain
        ///          function pointer whose target is \c default_write_handler,
        ///          since that handler is already invoked separately. \a f is
        ///          identified as \c default_write_handler by comparing
        ///          \c f.target<void(*)(std::error_code const&, parcel const&)>()
        ///          against \c &default_write_handler; any other target
        ///          (including handlers with no such target, e.g. lambdas or
        ///          functors) causes \a f to be invoked normally. This only
        ///          recognizes a handler made in this module: the vtables of
        ///          hpx::function are not shared between modules, so
        ///          f.target() finds nothing in one made elsewhere (see
        ///          parcelset::put_parcel(parcel&&)). If \a f is skipped and
        ///          \a ec reports an error, nothing is rethrown: this may run
        ///          on a thread of the parcelport, where an exception would end
        ///          the program. If the action of \a p has a continuation, the
        ///          error is sent to the continuation's LCO instead (see
        ///          parcel::trigger_continuation_error), on a thread of its
        ///          own. So is the error of a parcel that carries a value to an
        ///          LCO, to that LCO (see parcel::trigger_destination_error).
        ///          Otherwise an error that wasn't \a handled is reported
        ///          (written to std::cerr, and logged).
        static void invoke_if_not_default_handler(write_handler_type const& f,
            std::error_code const& ec, parcel const& p, bool handled = false);

        /// \brief Install a new write handler, replacing the previously
        ///        installed one.
        ///
        /// \param f The new write handler to install.
        ///
        /// \return The previously installed write handler.
        parcel_write_handler_type set_write_handler(
            parcel_write_handler_type f);

        bool enum_parcelports(
            hpx::move_only_function<bool(std::string const&)> const& f) const;

        std::int64_t get_incoming_queue_length(bool /*reset*/) const
        {
            return 0;
        }

        std::int64_t get_outgoing_queue_length(bool reset) const;

    protected:
        destination_ptr find_appropriate_destination(
            naming::gid_type const& dest_gid);

        static locality find_endpoint(
            endpoints_type const& eps, std::string const& name);

    private:
#if defined(HPX_HAVE_FORCE_DISCONNECT)
        // The handler added for lost localities (see
        // detail::add_locality_lost_handler): has a thread of its own tell
        // the parcelports (see tell_locality_fenced).
        static void on_locality_lost(std::uint32_t id);

        // Tells the parcelports that failure detection has fenced the given
        // locality (see parcelport::locality_fenced).
        void tell_locality_fenced(std::uint32_t id);
#endif

        parcelport* find_parcelport(
            std::string const& type, error_code& = throws) const;

        /// \brief Attach the given parcel port to this handler
        void attach_parcelport(std::shared_ptr<parcelport> const& pp);

        /// The parcelports this handler is associated with, ordered by
        /// priority (negative if disabled). Several may have the same one, the
        /// first one attached comes first.
        using pports_type =
            std::multimap<int, std::shared_ptr<parcelport>, std::greater<int>>;
        pports_type pports_;

        // guards the traversal of pports_ in on_start_thread, which runs on
        // the threads of the parcelports, against the removal of parcelports
        // that failed to initialize
        mutable std::mutex pports_mtx_;

        /// The destinations found so far, by locality id. Filled only once all
        /// parcelports can be used, they don't change anymore then. An entry
        /// goes when its locality is disconnected, or when a parcelport's
        /// reach changes (see reachability_changed).
        using destination_cache_type =
            hpx::util::cache::lru_cache<std::uint32_t, destination_ptr>;
        mutex_type destinations_mtx_;
        destination_cache_type destinations_;

        // the number of times an entry was removed from destinations_
        std::uint64_t destinations_removed_;

        /// the endpoints corresponding to the parcel-ports
        endpoints_type endpoints_;

        /// the list of disconnected localities
        std::set<std::uint32_t> disconnected_localities_;

        /// The number of parcels for objects that can be migrated, sent to and
        /// received from another locality
        struct object_parcels
        {
            std::uint64_t sent = 0;
            std::uint64_t received = 0;
            bool leaving = false;
        };
        mutex_type object_parcels_mtx_;
        std::map<std::uint32_t, object_parcels> object_parcels_;

        /// Count a parcel to be sent, returns false if that locality is about
        /// to leave or was lost
        bool count_object_parcel(std::uint32_t locality_id);

        /// the thread-manager to use (optional)
        threads::threadmanager* tm_;

        /// Allow to use alternative parcel-ports (this is enabled only after
        /// the runtime systems of all localities are guaranteed to have
        /// reached a certain state).
        std::atomic<bool> use_alternative_parcelports_;
        std::atomic<bool> enable_parcel_handling_;

        /// Store message handlers for actions
        mutex_type handlers_mtx_;
        message_handler_map handlers_;
        bool const load_message_handlers_;

        /// Count number of (outbound) parcels routed
        std::atomic<std::int64_t> count_routed_;

        /// global exception handler for unhandled exceptions thrown from the
        /// parcel layer
        mutable mutex_type mtx_;
        parcel_write_handler_type write_handler_;

        /// cache whether networking has been enabled
        bool is_networking_enabled_;

        // The work held until the thread manager runs (see
        // hold_until_running). The parcelports check 'holding_' without
        // taking the lock. It is changed only with the lock held, so work
        // that is added to 'held_work_' under the lock while it is set is
        // either run by release_held or dropped by the destructor: none is
        // left behind.
        //
        // Resetting it publishes the running thread manager: it is reset
        // with release after the thread manager runs, and a parcelport that
        // reads 'false' with acquire creates threads right away, so it has to
        // see the scheduler queues created by run(). Work is held from the
        // start, as the parcelports start before the thread manager runs.
        std::atomic<bool> holding_{true};
        std::mutex held_mtx_;
        std::vector<hpx::move_only_function<void()>> held_work_;

    public:
        bool is_networking_enabled() const
        {
            return is_networking_enabled_;
        }

        static std::vector<plugins::parcelport_factory_base*>&
        get_parcelport_factories();

        static void init(
            int* argc, char*** argv, util::command_line_handling& cfg);
        static void init(hpx::resource::partitioner& rp);
    };

    HPX_CXX_EXPORT HPX_EXPORT std::vector<std::string>
    load_runtime_configuration();
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

#endif
