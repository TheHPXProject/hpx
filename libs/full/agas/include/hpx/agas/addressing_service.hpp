//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2011-2026 Hartmut Kaiser
//  Copyright (c) 2016 Parsa Amini
//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/agas/agas_fwd.hpp>
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/cache.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/synchronization.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::agas {

#if defined(HPX_HAVE_NETWORKING)
    HPX_CXX_EXPORT HPX_EXPORT void destroy_big_boot_barrier();
#endif

    /// \cond NOINTERNAL
    /// Provides address resolution and registration services for AGAS.
    HPX_CXX_EXPORT struct addressing_service
    {
    public:
        HPX_NON_COPYABLE(addressing_service);

    public:
        using component_id_type = components::component_type;

        using iterate_names_return_type = std::map<std::string, hpx::id_type>;

        using iterate_types_function_type =
            hpx::function<void(std::string const&, components::component_type),
                true>;

        using mutex_type = hpx::spinlock;

        // gva cache
        struct gva_cache_key;

        using gva_cache_type = hpx::util::cache::lru_cache<gva_cache_key, gva,
            hpx::util::cache::statistics::local_full_statistics>;

        // A null address marks an object as away. A non-null address records
        // the current LVA after the object has migrated back to this locality.
        using migrated_objects_table_type =
            std::map<naming::gid_type, naming::address_type>;
        using refcnt_requests_type = std::map<naming::gid_type, std::int64_t>;

        mutable hpx::shared_mutex gva_cache_mtx_;
        std::shared_ptr<gva_cache_type> gva_cache_;

        mutable mutex_type migrated_objects_mtx_ =
            mutex_type("addressing_service::migrated_objects_mtx");
        migrated_objects_table_type migrated_objects_table_;

        mutable mutex_type console_cache_mtx_ =
            mutex_type("addressing_service::console_cache_mtx");
        std::uint32_t console_cache_;

        std::size_t const max_refcnt_requests_;

        mutex_type refcnt_requests_mtx_ =
            mutex_type("addressing_service::refcnt_requests_mtx");
        std::size_t refcnt_requests_count_;
        bool enable_refcnt_caching_;

        std::shared_ptr<refcnt_requests_type> refcnt_requests_;

        service_mode const service_type;
        runtime_mode const runtime_type;

        bool const caching_;
        bool const range_caching_;
        threads::thread_priority const action_priority_;

        std::uint64_t rts_lva_;

        std::unique_ptr<component_namespace> component_ns_;
        std::unique_ptr<locality_namespace> locality_ns_;
        symbol_namespace symbol_ns_;
        primary_namespace primary_ns_;

        std::atomic<hpx::state> state_;
        naming::gid_type locality_;

        /// How a locality became known to this instance, which decides whether
        /// hpx::force_disconnect may remove it.
        enum class resolved_locality_state : std::uint8_t
        {
            /// Started with the application, or learned about by resolving
            /// its address. hpx::force_disconnect rejects it.
            connected,
            /// Connected after the application started and registered as
            /// such here, which only the console does. hpx::force_disconnect
            /// accepts it.
            connecting,
            /// Claimed by an hpx::force_disconnect call that is still removing
            /// it. Further claims are rejected until the entry is erased.
            disconnecting
        };

        /// What this instance knows about one locality.
        struct resolved_locality
        {
            /// The endpoints of the locality, if known (null or empty
            /// otherwise).
            ///
            /// They are shared with the callers of resolve_locality(), which
            /// keep them alive on their own: the entry itself is erased once
            /// the locality is unregistered or disconnected, which may happen
            /// concurrently with their use (a reference into the entry would
            /// dangle). The map they point to is never modified, an entry
            /// that gets other endpoints gets a new one instead, so they can
            /// be read without holding resolved_localities_mtx_.
            std::shared_ptr<parcelset::endpoints_type const> endpoints;
            resolved_locality_state state;
        };

        mutable hpx::shared_mutex resolved_localities_mtx_;
        using resolved_localities_type =
            std::map<naming::gid_type, resolved_locality>;
        resolved_localities_type resolved_localities_;

        explicit addressing_service(util::runtime_configuration const& ini_);

#if defined(HPX_HAVE_NETWORKING)
        ~addressing_service()
        {
            destroy_big_boot_barrier();
        }
#else
        ~addressing_service() = default;
#endif

        void bootstrap(parcelset::endpoints_type const& endpoints,
            util::runtime_configuration& rtcfg);
        void initialize(std::uint64_t rts_lva);

        /// \brief Adjust the size of the local AGAS Address resolution cache
        void adjust_local_cache_size(std::size_t) const;

        state get_status() const
        {
            return state_.load();
        }

        void set_status(state new_state)
        {
            state_.store(new_state);
        }

        naming::gid_type const& get_local_locality(
            error_code& /*ec*/ = throws) const
        {
            return locality_;
        }

        void set_local_locality(naming::gid_type const& g);
        /// Record the endpoints of the console (the root locality). They
        /// are taken by value and moved into the cache.
        void register_console(parcelset::endpoints_type eps);

        bool is_bootstrap() const
        {
            return service_type == service_mode::bootstrap;
        }

        /// \brief Returns whether this addressing_service represents the console
        ///        locality.
        bool is_console() const
        {
            return runtime_type == runtime_mode::console;
        }

        /// \brief Returns whether this addressing_service is connecting to a
        ///        running application
        bool is_connecting() const
        {
            return runtime_type == runtime_mode::connect;
        }

        /// \brief Return whether a locality joined while connecting.
        ///
        /// \param locality The locality GID to inspect. If locality is invalid,
        ///                 return the connecting status of the calling
        ///                 locality.
        ///
        /// \returns `true` if the locality connected late, also while it is
        ///          being removed and after it was disconnected, and `false`
        ///          for a locality that started with the application.
        bool is_connecting(hpx::naming::gid_type const& locality) const;

        /// \brief Atomically claim a connecting locality for disconnection.
        ///
        /// \param locality The locality GID to claim.
        ///
        /// \returns `true` if this call changed the locality state from
        ///          connecting to disconnecting, and `false` otherwise.
        bool mark_connecting_locality_as_disconnecting(
            hpx::naming::gid_type const& locality);

        /// \brief Release a claim made by
        ///        mark_connecting_locality_as_disconnecting.
        ///
        /// \param locality The locality GID to release.
        ///
        /// \returns `true` if this call changed the locality state from
        ///          disconnecting back to connecting, and `false` otherwise.
        bool mark_disconnecting_locality_as_connecting(
            hpx::naming::gid_type const& locality);

        bool resolve_locally_known_addresses(
            naming::gid_type const& id, naming::address& addr) const;

        void register_server_instances();
        void unregister_server_instances(hpx::error_code& ec = hpx::throws);

        // FIXME: document (add comments)
        void garbage_collect_non_blocking(error_code& ec = throws);

        // FIXME: document (add comments)
        void garbage_collect(error_code& ec = throws);

        static std::int64_t synchronize_with_async_incref(
            std::int64_t old_credit, hpx::id_type const& id,
            std::int64_t compensated_credit);

        server::primary_namespace& get_local_primary_namespace_service()
        {
            return primary_ns_.get_service();
        }

        naming::address::address_type get_primary_ns_lva() const
        {
            return primary_ns_.ptr();
        }

        naming::address::address_type get_symbol_ns_lva() const
        {
            return symbol_ns_.ptr();
        }

        server::component_namespace* get_local_component_namespace_service()
            const
        {
            return component_ns_->get_service();
        }

        server::locality_namespace* get_local_locality_namespace_service() const
        {
            return locality_ns_->get_service();
        }

        server::symbol_namespace& get_local_symbol_namespace_service() const
        {
            return symbol_ns_.get_service();
        }

        naming::address::address_type get_runtime_support_lva() const
        {
            return reinterpret_cast<naming::address::address_type>(rts_lva_);
        }

    protected:
        void launch_bootstrap(parcelset::endpoints_type const& endpoints,
            util::runtime_configuration& rtcfg);

        naming::address resolve_full_postproc(naming::gid_type const& id,
            primary_namespace::resolved_type const&);
        bool bind_postproc(
            naming::gid_type const& id, gva const& g, future<bool> f);

        /// Return whether the object is currently marked as away.
        bool was_object_migrated_locked(naming::gid_type const& id) const;
        /// Erase a resident record only if it still refers to the given LVA.
        void erase_migrated_object(
            naming::gid_type const& id, naming::address_type lva);

    private:
        /// Move a locality from one state to another under the resolved
        /// localities lock. Returns `false` if it is unknown or not in \a from.
        bool transition_resolved_locality(hpx::naming::gid_type const& locality,
            resolved_locality_state from, resolved_locality_state to);

        /// Assumes that \a refcnt_requests_mtx_ is locked. Sends the pending
        /// requests from a new thread once enough of them have been collected
        /// (or right away if caching is disabled), as the caller may be
        /// destroying an id_type while holding locks.
        void send_refcnt_requests(
            std::unique_lock<mutex_type>& l, error_code& ec = throws);

        /// Assumes that \a refcnt_requests_mtx_ is locked. Sends the pending
        /// requests on the calling thread.
        void send_refcnt_requests_non_blocking(
            std::unique_lock<mutex_type>& l, error_code& ec);

        /// Assumes that \a refcnt_requests_mtx_ is locked, unlocks it. Takes
        /// the pending requests out, returns nullptr if there are none.
        std::shared_ptr<refcnt_requests_type> take_refcnt_requests(
            std::unique_lock<mutex_type>& l);

        /// Posts the given requests to the localities managing the ids,
        /// ignoring errors caused by disconnected localities.
        static void post_refcnt_requests(
            refcnt_requests_type const& requests, error_code& ec);

        /// Assumes that \a refcnt_requests_mtx_ is locked.
        std::vector<hpx::future<std::vector<std::int64_t>>>
        send_refcnt_requests_async(std::unique_lock<mutex_type>& l);

        /// Assumes that \a refcnt_requests_mtx_ is locked.
        void send_refcnt_requests_sync(
            std::unique_lock<mutex_type>& l, error_code& ec);

    public:
        // Helper functions to access the current cache statistics
        std::uint64_t get_cache_entries(bool) const;
        std::uint64_t get_cache_hits(bool) const;
        std::uint64_t get_cache_misses(bool) const;
        std::uint64_t get_cache_evictions(bool) const;
        std::uint64_t get_cache_insertions(bool) const;

        std::uint64_t get_cache_get_entry_count(bool reset) const;
        std::uint64_t get_cache_insertion_entry_count(bool reset) const;
        std::uint64_t get_cache_update_entry_count(bool reset) const;
        std::uint64_t get_cache_erase_entry_count(bool reset) const;

        std::uint64_t get_cache_get_entry_time(bool reset) const;
        std::uint64_t get_cache_insertion_entry_time(bool reset) const;
        std::uint64_t get_cache_update_entry_time(bool reset) const;
        std::uint64_t get_cache_erase_entry_time(bool reset) const;

    public:
        /// \brief Add a locality to the runtime.
        ///
        /// The endpoints are taken by value and moved into the cache.
        bool register_locality(parcelset::endpoints_type endpoints,
            naming::gid_type& prefix, std::uint32_t num_threads,
            bool is_connecting, error_code& ec = throws);

        /// \brief Give a registered locality an explicit name (see the
        ///        configuration setting hpx.locality_name).
        ///
        /// Called on the root locality only, while the locality registers.
        /// Returns false if another locality has the name already.
        bool assign_locality_name(
            naming::gid_type const& locality, std::string const& name);

        /// \brief Release the explicit name of the given locality, so that
        ///        another one can take it.
        ///
        /// Called for a locality that is found lost: one that disconnects
        /// releases its name when it is unregistered. Doesn't wait for the
        /// root locality, which does nothing if the name is gone already.
        void release_locality_name(std::uint32_t locality_id) noexcept;

        /// \brief Return the explicit name of the given locality, or an empty
        ///        string if it has none.
        std::string get_locality_name(
            naming::gid_type const& locality, error_code& ec = throws);

        /// \brief Resolve a locality to its prefix.
        ///
        /// \returns Returns the endpoints of the locality, or nullptr if it
        ///          can't be resolved (the error is reported through \a ec).
        ///          They are shared with the cache entry, which may be erased
        ///          concurrently once the locality is disconnected: the
        ///          returned pointer keeps them alive. The endpoints are never
        ///          modified once they are returned.
        std::shared_ptr<parcelset::endpoints_type const> resolve_locality(
            naming::gid_type const& gid, error_code& ec = throws);

        bool has_resolved_locality(naming::gid_type const& gid) const;

        /// \brief Remove a locality from the runtime.
        bool unregister_locality(
            naming::gid_type const& gid, error_code& ec = throws);

        /// \brief remove given locality from locality cache
        void remove_resolved_locality(naming::gid_type const& gid);

        /// \brief Get locality locality_id of the console locality.
        ///
        /// \param locality   [out] The locality_id value uniquely identifying the
        ///                   console locality. This is valid only, if the
        ///                   return value of this function is true.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          This function returns \a true if a console locality_id
        ///                   exists and returns \a false otherwise.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        bool get_console_locality(
            naming::gid_type& locality, error_code& ec = throws);

        /// \brief Query for the locality_ids of all known localities.
        ///
        /// This function returns the locality_ids of all localities known to the
        /// AGAS server or all localities having a registered factory for a
        /// given component type.
        ///
        /// \param locality_ids [out] The vector will contain the prefixes of all
        ///                   localities registered with the AGAS server. The
        ///                   returned vector holds the prefixes representing
        ///                   the runtime_support components of these
        ///                   localities.
        /// \param type       [in] The component type will be used to determine
        ///                   the set of prefixes having a registered factory
        ///                   for this component. The default value for this
        ///                   parameter is \a components#component_enum_type#invalid,
        ///                   which will return prefixes of all localities.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise, it throws an instance
        ///                   of hpx#exception.
        bool get_localities(std::vector<naming::gid_type>& locality_ids,
            components::component_type type, error_code& ec = throws) const;

        bool get_localities(std::vector<naming::gid_type>& locality_ids,
            error_code& ec = throws) const
        {
            return get_localities(locality_ids,
                to_int(components::component_enum_type::invalid), ec);
        }

        /// \brief Query for the number of all known localities.
        ///
        /// This function returns the number of localities known to the AGAS server
        /// or the number of localities having a registered factory for a given
        /// component type.
        ///
        /// \param type       [in] The component type will be used to determine
        ///                   the set of prefixes having a registered factory
        ///                   for this component. The default value for this
        ///                   parameter is \a components#component_type#invalid,
        ///                   which will return prefixes of all localities.
        ///
        /// \returns A future that becomes ready with the number of matching
        ///          localities.
        hpx::future<std::uint32_t> get_num_localities_async(
            components::component_type type = to_int(
                hpx::components::component_enum_type::invalid)) const;

        /// \brief Query for the number of all known localities.
        ///
        /// This function returns the number of localities known to the AGAS server
        /// or the number of localities having a registered factory for a given
        /// component type.
        ///
        /// \param type       [in] The component type will be used to determine
        ///                   the set of prefixes having a registered factory
        ///                   for this component. The default value for this
        ///                   parameter is \a components#component_type#invalid,
        ///                   which will return prefixes of all localities.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise, it throws an instance
        ///                   of hpx#exception.
        std::uint32_t get_num_localities(
            components::component_type type, error_code& ec = throws) const;

        /// \brief Query for the number of all known localities.
        ///
        /// This function returns the number of localities known to the AGAS server
        /// or the number of localities having a registered factory for a given
        /// component type.
        ///
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise, it throws an instance
        ///                   of hpx#exception.
        std::uint32_t get_num_localities(error_code& ec = throws) const
        {
            return get_num_localities(
                to_int(hpx::components::component_enum_type::invalid), ec);
        }

        hpx::future<std::uint32_t> get_num_overall_threads_async() const;

        std::uint32_t get_num_overall_threads(error_code& ec = throws) const;

        hpx::future<std::vector<std::uint32_t>> get_num_threads_async() const;

        std::vector<std::uint32_t> get_num_threads(
            error_code& ec = throws) const;

        /// \brief Return a unique id usable as a component type.
        ///
        /// This function returns the component type id associated with the
        /// given component name. If this is the first request for this
        /// component name a new unique id will be created.
        ///
        /// \param name       [in] The component name (string) to get the
        ///                   component type for.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          The function returns the currently associated
        ///                   component type. Any error results in an
        ///                   exception thrown from this function.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        components::component_type get_component_id(
            std::string const& name, error_code& ec = throws) const;

        void iterate_types(iterate_types_function_type const& f,
            error_code& ec = throws) const;

        std::string get_component_type_name(
            components::component_type id, error_code& ec = throws) const;

        /// \brief Register a factory for a specific component type
        ///
        /// This function allows to register a component factory for a given
        /// locality and component type.
        ///
        /// \param locality_id  [in] The locality value uniquely identifying the
        ///                   given locality the factory needs to be registered
        ///                   for.
        /// \param name       [in] The component name (string) to register a
        ///                   factory for the given component type for.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          The function returns the currently associated
        ///                   component type. Any error results in an
        ///                   exception thrown from this function. The returned
        ///                   component type is the same as if the function
        ///                   \a get_component_id was called using the same
        ///                   component name.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        components::component_type register_factory(
            naming::gid_type const& locality_id, std::string const& name,
            error_code& ec = throws) const
        {
            return register_factory(
                naming::get_locality_id_from_gid(locality_id), name, ec);
        }

        components::component_type register_factory(std::uint32_t locality_id,
            std::string const& name, error_code& ec = throws) const;

        /// \brief Get unique range of freely assignable global ids.
        ///
        /// Every locality needs to be able to assign global ids to different
        /// components without having to consult the AGAS server for every id
        /// to generate. This function can be called to preallocate a range of
        /// ids usable for this purpose.
        ///
        /// \param count      [in] The number of global ids to be generated.
        /// \param lower_bound
        ///                   [out] The lower bound of the assigned id range.
        ///                   The returned value can be used as the first id
        ///                   to assign. This is valid only, if the return
        ///                   value of this function is true.
        /// \param upper_bound
        ///                   [out] The upper bound of the assigned id range.
        ///                   The returned value can be used as the last id
        ///                   to assign. This is valid only, if the return
        ///                   value of this function is true.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          This function returns \a true if a new range has
        ///                   been generated (it has been called for the first
        ///                   time for the given locality) and returns \a false
        ///                   if this locality already got a range assigned in
        ///                   an earlier call. Any error results in an exception
        ///                   thrown from this function.
        ///
        /// \note             This function assigns a range of global ids usable
        ///                   by the given locality for newly created components.
        ///                   Any of the returned global ids still has to be
        ///                   bound to a local address, either by calling
        ///                   \a bind or \a bind_range.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        bool get_id_range(std::uint64_t count, naming::gid_type& lower_bound,
            naming::gid_type& upper_bound, error_code& ec = throws);

        /// \brief Bind a global address to a local address.
        ///
        /// Every element in the HPX namespace has a unique global address
        /// (global id). This global address has to be associated with a concrete
        /// local address to be able to address an instance of a component using
        /// its global address.
        ///
        /// \param id         [in] The global address which has to be bound to
        ///                   the local address.
        /// \param addr       [in] The local address to be bound to the global
        ///                   address.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          This function returns \a true, if this global id
        ///                   got associated with an local address. It returns
        ///                   \a false otherwise.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        ///
        /// \note             Binding a gid to a local address sets its global
        ///                   reference count to one.
        bool bind_local(naming::gid_type const& id, naming::address const& addr,
            error_code& ec = throws)
        {
            return bind_range_local(id, 1, addr, 0, ec);
        }

        hpx::future<bool> bind_async(naming::gid_type const& id,
            naming::address const& addr, std::uint32_t locality_id)
        {
            return bind_range_async(
                id, 1, addr, 0, naming::get_gid_from_locality_id(locality_id));
        }

        hpx::future<bool> bind_async(naming::gid_type const& id,
            naming::address const& addr, naming::gid_type const& locality)
        {
            return bind_range_async(id, 1, addr, 0, locality);
        }

        /// \brief Bind unique range of global ids to given base address
        ///
        /// Every locality needs to be able to bind global ids to different
        /// components without having to consult the AGAS server for every id
        /// to bind. This function can be called to bind a range of consecutive
        /// global ids to a range of consecutive local addresses (separated by
        /// a given \a offset).
        ///
        /// \param lower_id   [in] The lower bound of the assigned id range.
        ///                   The value can be used as the first id to assign.
        /// \param count      [in] The number of consecutive global ids to bind
        ///                   starting at \a lower_id.
        /// \param baseaddr   [in] The local address to bind to the global id
        ///                   given by \a lower_id. This is the base address
        ///                   for all additional local addresses to bind to the
        ///                   remaining global ids.
        /// \param offset     [in] The offset to use to calculate the local
        ///                   addresses to be bound to the range of global ids.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          This function returns \a true, if the given range
        ///                   was successfully bound. It returns \a false otherwise.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        ///
        /// \note             Binding a gid to a local address sets its global
        ///                   reference count to one.
        bool bind_range_local(naming::gid_type const& lower_id,
            std::uint64_t count, naming::address const& baseaddr,
            std::uint64_t offset, error_code& ec = throws);

        hpx::future<bool> bind_range_async(naming::gid_type const& lower_id,
            std::uint64_t count, naming::address const& baseaddr,
            std::uint64_t offset, naming::gid_type const& locality);

        hpx::future<bool> bind_range_async(naming::gid_type const& lower_id,
            std::uint64_t count, naming::address const& baseaddr,
            std::uint64_t offset, std::uint32_t locality_id)
        {
            return bind_range_async(lower_id, count, baseaddr, offset,
                naming::get_gid_from_locality_id(locality_id));
        }

        /// \brief Unbind a global address
        ///
        /// Remove the association of the given global address with any local
        /// address, which was bound to this global address. Additionally it
        /// returns the local address which was bound at the time of this call.
        ///
        /// \param id         [in] The global address (id) for which the
        ///                   association has to be removed.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          The function returns \a true if the association
        ///                   has been removed, and it returns \a false if no
        ///                   association existed. Any error results in an
        ///                   exception thrown from this function.
        ///
        /// \note             You can unbind only global ids bound using the
        ///                   function \a bind. Do not use this function to
        ///                   unbind any of the global ids bound using
        ///                   \a bind_range.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        ///
        /// \note             This function will raise an error if the global
        ///                   reference count of the given gid is not zero!
        bool unbind_local(naming::gid_type const& id, error_code& ec = throws)
        {
            return unbind_range_local(id, 1, ec);
        }

        /// \brief Unbind a global address
        ///
        /// Remove the association of the given global address with any local
        /// address, which was bound to this global address. Additionally it
        /// returns the local address which was bound at the time of this call.
        ///
        /// \param id         [in] The global address (id) for which the
        ///                   association has to be removed.
        /// \param addr       [out] The local address which was associated with
        ///                   the given global address (id).
        ///                   This is valid only if the return value of this
        ///                   function is true.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          The function returns \a true if the association
        ///                   has been removed, and it returns \a false if no
        ///                   association existed. Any error results in an
        ///                   exception thrown from this function.
        ///
        /// \note             You can unbind only global ids bound using the
        ///                   function \a bind. Do not use this function to
        ///                   unbind any of the global ids bound using
        ///                   \a bind_range.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        ///
        /// \note             This function will raise an error if the global
        ///                   reference count of the given gid is not zero!
        bool unbind_local(naming::gid_type const& id, naming::address& addr,
            error_code& ec = throws)
        {
            return unbind_range_local(id, 1, addr, ec);
        }

        /// \brief Unbind the given range of global ids
        ///
        /// \param lower_id   [in] The lower bound of the assigned id range.
        ///                   The value must the first id of the range as
        ///                   specified to the corresponding call to
        ///                   \a bind_range.
        /// \param count      [in] The number of consecutive global ids to unbind
        ///                   starting at \a lower_id. This number must be
        ///                   identical to the number of global ids bound by
        ///                   the corresponding call to \a bind_range
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          This function returns \a true if a new range has
        ///                   been generated (it has been called for the first
        ///                   time for the given locality) and returns \a false
        ///                   if this locality already got a range assigned in
        ///                   an earlier call. Any error results in an exception
        ///                   thrown from this function.
        ///
        /// \note             You can unbind only global ids bound using the
        ///                   function \a bind_range. Do not use this function
        ///                   to unbind any of the global ids bound using
        ///                   \a bind.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        ///
        /// \note             This function will raise an error if the global
        ///                   reference count of the given gid is not zero!
        bool unbind_range_local(naming::gid_type const& lower_id,
            std::uint64_t count, error_code& ec = throws)
        {
            naming::address addr;
            return unbind_range_local(lower_id, count, addr, ec);
        }

        /// \brief Unbind the given range of global ids
        ///
        /// \param lower_id   [in] The lower bound of the assigned id range.
        ///                   The value must the first id of the range as
        ///                   specified to the corresponding call to
        ///                   \a bind_range.
        /// \param count      [in] The number of consecutive global ids to unbind
        ///                   starting at \a lower_id. This number must be
        ///                   identical to the number of global ids bound by
        ///                   the corresponding call to \a bind_range
        /// \param addr       [out] The local address which was associated with
        ///                   the given global address (id).
        ///                   This is valid only if the return value of this
        ///                   function is true.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          This function returns \a true if a new range has
        ///                   been generated (it has been called for the first
        ///                   time for the given locality) and returns \a false
        ///                   if this locality already got a range assigned in
        ///                   an earlier call.
        ///
        /// \note             You can unbind only global ids bound using the
        ///                   function \a bind_range. Do not use this function
        ///                   to unbind any of the global ids bound using
        ///                   \a bind.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        ///
        /// \note             This function will raise an error if the global
        ///                   reference count of the given gid is not zero!
        bool unbind_range_local(naming::gid_type const& lower_id,
            std::uint64_t count, naming::address& addr,
            error_code& ec = throws);

        hpx::future<naming::address> unbind_range_async(
            naming::gid_type const& lower_id, std::uint64_t count = 1);

        /// \brief Test whether the given address refers to a local object.
        ///
        /// This function will test whether the given address refers to an object
        /// living on the locality of the caller.
        ///
        /// \param id         [in] The address to test.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        /// \returns          This function returns \a true if the passed address
        ///                   refers to an object which lives on the locality of
        ///                   the caller.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        bool is_local_address_cached(
            naming::gid_type const& id, error_code& ec = throws)
        {
            naming::address addr;
            return is_local_address_cached(id, addr, ec);
        }

        bool is_local_address_cached(naming::gid_type const& id,
            naming::address& addr, error_code& ec = throws);

        bool is_local_address_cached(naming::gid_type const& id,
            naming::address& addr, std::pair<bool, components::pinned_ptr>& r,
            hpx::move_only_function<std::pair<bool, components::pinned_ptr>(
                naming::address const&)>&& f,
            error_code& ec = throws);

        bool is_local_lva_encoded_address(std::uint64_t msb) const;

        /// \brief Resolve a given global address (\a id) to its associated local
        ///        address.
        ///
        /// This function returns the local address which is currently associated
        /// with the given global address (\a id).
        ///
        /// \param id         [in] The global address (\a id) for which the
        ///                   associated local address should be returned.
        /// \param addr       [out] The local address which currently is
        ///                   associated with the given global address (id),
        ///                   this is valid only if the return value of this
        ///                   function is true.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          This function returns \a true if the global
        ///                   address has been resolved successfully (there
        ///                   exists an association to a local address) and the
        ///                   associated local address has been returned. The
        ///                   function returns \a false if no address is
        ///                   available right now: no association exists for
        ///                   the given global address, or the object it refers
        ///                   to is being migrated. Any error results
        ///                   in an exception thrown from this function.
        ///
        /// \note             This function doesn't wait for a migration to end
        ///                   (unless networking is disabled), use
        ///                   \a resolve_async for that. A parcel is routed if
        ///                   its destination can't be resolved here, see
        ///                   \a route.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        bool resolve_local(naming::gid_type const& id, naming::address& addr,
            error_code& ec = throws)
        {
            // Try the cache
            if (caching_)
            {
                if (resolve_cached(id, addr, ec))
                    return true;

                if (ec)
                    return false;
            }

            return resolve_full_local(id, addr, ec);
        }

        bool resolve_local(hpx::id_type const& id, naming::address& addr,
            error_code& ec = throws)
        {
            return resolve_local(id.get_gid(), addr, ec);
        }

        naming::address resolve_local(
            naming::gid_type const& id, error_code& ec = throws)
        {
            naming::address addr;
            resolve_local(id, addr, ec);
            return addr;
        }

        naming::address resolve_local(
            hpx::id_type const& id, error_code& ec = throws)
        {
            naming::address addr;
            resolve_local(id.get_gid(), addr, ec);
            return addr;
        }

        ///////////////////////////////////////////////////////////////////////////
        hpx::future_or_value<naming::address> resolve_async(
            naming::gid_type const& id);

        hpx::future_or_value<naming::address> resolve_async(
            hpx::id_type const& id)
        {
            return resolve_async(id.get_gid());
        }

        ///////////////////////////////////////////////////////////////////////////
        hpx::future_or_value<id_type> get_colocation_id_async(
            hpx::id_type const& id);

        ///////////////////////////////////////////////////////////////////////////
        bool resolve_full_local(naming::gid_type const& id,
            naming::address& addr, error_code& ec = throws);

        bool resolve_full_local(hpx::id_type const& id, naming::address& addr,
            error_code& ec = throws)
        {
            return resolve_full_local(id.get_gid(), addr, ec);
        }

        naming::address resolve_full_local(
            naming::gid_type const& id, error_code& ec = throws)
        {
            naming::address addr;
            resolve_full_local(id, addr, ec);
            return addr;
        }

        naming::address resolve_full_local(
            hpx::id_type const& id, error_code& ec = throws)
        {
            naming::address addr;
            resolve_full_local(id.get_gid(), addr, ec);
            return addr;
        }

        hpx::future_or_value<naming::address> resolve_full_async(
            naming::gid_type const& id);

        hpx::future_or_value<naming::address> resolve_full_async(
            hpx::id_type const& id)
        {
            return resolve_full_async(id.get_gid());
        }

        bool resolve_cached(naming::gid_type const& id, naming::address& addr,
            error_code& ec = throws) const;

        bool resolve_cached(hpx::id_type const& id, naming::address& addr,
            error_code& ec = throws)
        {
            return resolve_cached(id.get_gid(), addr, ec);
        }

        ///////////////////////////////////////////////////////////////////////////
        // Bulk version.
        bool resolve_local(naming::gid_type const* gids, naming::address* addrs,
            std::size_t size, hpx::detail::dynamic_bitset<>& locals,
            error_code& ec = throws)
        {
            // Try the cache.
            if (caching_)
            {
                bool const all_resolved =
                    resolve_cached(gids, addrs, size, locals, ec);
                if (ec)
                    return false;
                if (all_resolved)
                    return true;    // Nothing more to do.
            }

            return resolve_full_local(gids, addrs, size, locals, ec);
        }

        bool resolve_full_local(naming::gid_type const* gids,
            naming::address* addrs, std::size_t size,
            hpx::detail::dynamic_bitset<>& locals, error_code& ec = throws);

        bool resolve_cached(naming::gid_type const* gids,
            naming::address* addrs, std::size_t size,
            hpx::detail::dynamic_bitset<>& locals,
            error_code& ec = throws) const;

#if defined(HPX_HAVE_NETWORKING)
        /// \brief Route the given parcel to the appropriate AGAS service instance
        ///
        /// This function sends the given parcel to the AGAS service instance which
        /// manages the parcel's destination GID. This service instance will resolve
        /// the GID and either send (route) the parcel to the correct locality or
        /// it will deliver the parcel to the local action manager.
        ///
        /// \param p          [in] this is the parcel which has to be routed to the
        ///                   AGAS service instance managing the destination GID.
        /// \param local_priority [in]
        ///
        /// \note             The route operation is asynchronous, thus it returns
        ///                   before the parcel has been delivered to its
        ///                   destination. Once it has taken the handler, a
        ///                   failure goes to the handler, it isn't thrown.
        void route(parcelset::parcel p,
            hpx::function<void(
                std::error_code const&, parcelset::parcel const&)>&&,
            threads::thread_priority local_priority =
                threads::thread_priority::default_);
#endif

        /// \brief Increment the global reference count for the given id
        ///
        /// \param gid        [in] The global address (id) for which the
        ///                   global reference count has to be incremented.
        /// \param credits    [in] The number of reference counts to add for
        ///                   the given id.
        /// \param keep_alive [in] Id to keep alive (if valid)
        ///
        /// \returns          Whether the operation was successful.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        hpx::future_or_value<std::int64_t> incref_async(
            naming::gid_type const& gid, std::int64_t credits = 1,
            hpx::id_type const& keep_alive = hpx::invalid_id);

        ///  \cond NOINTERN
        std::int64_t incref_async_helper(naming::gid_type const& gid,
            std::int64_t credits = 1,
            hpx::id_type const& keep_alive = hpx::invalid_id);
        /// \endcond

        std::int64_t incref(naming::gid_type const& gid,
            std::int64_t credits = 1, error_code& ec = throws)
        {
            auto result = incref_async(gid, credits);
            if (result.has_value())
            {
                return HPX_MOVE(result).get_value();
            }
            return result.get_future().get(ec);
        }

        /// \brief Decrement the global reference count for the given id
        ///
        /// \param id         [in] The global address (id) for which the
        ///                   global reference count has to be decremented.
        /// \param credits    [in] The number of reference counts to add for
        ///                   the given id.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          The global reference count after the decrement.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        void decref(naming::gid_type const& id, std::int64_t credits = 1,
            error_code& ec = throws);

        /// \brief Invoke the supplied \a hpx#function for every registered global
        ///        name.
        ///
        /// This function iterates over all registered global ids and
        /// returns every found entry matching the given name pattern.
        /// Any error results in an exception thrown (or reported) from this
        /// function.
        ///
        /// \param pattern    [in] pattern (possibly using wildcards) to match
        ///                   all existing entries against
        ///
        hpx::future<iterate_names_return_type> iterate_ids(
            std::string const& pattern) const;

        /// \brief Register a global name with a global address (id)
        ///
        /// This function registers an association between a global name
        /// (string) and a global address (id) usable with one of the functions
        /// above (bind, unbind, and resolve).
        ///
        /// \param name       [in] The global name (string) to be associated
        ///                   with the global address.
        /// \param id         [in] The global address (id) to be associated
        ///                   with the global address.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          The function returns \a true if the global name
        ///                   was registered. It returns false if the global name is
        ///                   not registered.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        bool register_name(std::string const& name, naming::gid_type const& id,
            error_code& ec = throws) const;

        hpx::future<bool> register_name_async(
            std::string const& name, hpx::id_type const& id) const;

        bool register_name(std::string const& name, hpx::id_type const& id,
            error_code& ec = throws) const;

        /// \brief Unregister a global name (release any existing association).
        ///
        /// This function releases any existing association of the given global
        /// name with a global address (id).
        ///
        /// \param name [in] The global name (string) for which any association
        ///        with a global address (id) has to be released.
        ///
        /// \returns A future that becomes ready with the global id that was
        ///          associated with the given name.
        hpx::future<hpx::id_type> unregister_name_async(
            std::string const& name) const;

        /// Remove a name only if its current binding identifies \p expected.
        /// The comparison and removal happen atomically in the symbol namespace.
        hpx::future<bool> unregister_name_async(
            std::string const& name, hpx::id_type const& expected) const;

        /// \brief Unregister a global name (release any existing association)
        ///
        /// This function releases any existing association of the given global
        /// name with a global address (id).
        ///
        /// \param name       [in] The global name (string) for which any
        ///                   association with a global address (id) has to be
        ///                   released.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \returns          The global id that was associated with the given name.
        ///                   Any error results in an exception thrown from this function.
        ///
        /// \note             As long as \a ec is not pre-initialized to
        ///                   \a hpx#throws this function doesn't
        ///                   throw but returns the result code using the
        ///                   parameter \a ec. Otherwise it throws an instance
        ///                   of hpx#exception.
        hpx::id_type unregister_name(
            std::string const& name, error_code& ec = throws) const;

        /// \brief Query for the global address associated with a given global name.
        ///
        /// This function returns the global address associated with the given
        /// global name.
        ///
        /// \param name [in] The global name (string) for which the currently
        ///        associated global address has to be retrieved.
        ///
        /// \returns A future holding the global id currently associated with the
        ///          given global name.
        hpx::future<hpx::id_type> resolve_name_async(
            std::string const& name) const;

        /// \brief Query for the global address associated with a given global name.
        ///
        /// This function returns the global address associated with the given
        /// global name.
        ///
        /// \param name [in] The global name (string) for which the currently
        ///                  associated global address has to be retrieved.
        /// \param ec [in,out] This represents the error status on exit. If this
        ///                    is pre-initialized to \a hpx#throws the function
        ///                    will throw on error instead.
        ///
        /// \returns The global id currently associated with the given global
        ///          name.
        ///
        /// \note As long as \a ec is not pre-initialized to \a hpx#throws this
        ///       function doesn't throw but returns the result code using the
        ///       parameter \a ec. Otherwise it throws an instance of
        ///       hpx#exception.
        hpx::id_type resolve_name(
            std::string const& name, error_code& ec = throws) const;

        /// \brief Install a listener for a given symbol namespace event.
        ///
        /// This function installs a listener for a given symbol namespace event.
        /// It returns a future which becomes ready as a result of the listener
        /// being triggered.
        ///
        /// \param name       [in] The global name (string) for which the given
        ///                   event should be triggered.
        /// \param call_for_past_events   [in, optional] Trigger the listener even
        ///                   if the given event has already happened in the past.
        ///                   The default for this parameter is \a false.
        ///
        /// \returns  A future instance encapsulating the global id which is
        ///           causing the registered listener to be triggered.
        ///
        /// \note    The only event type which is currently supported is
        ///          \a symbol_ns_bind, i.e. the listener is triggered whenever a
        ///          global id is registered with the given name.
        ///
        future<hpx::id_type> on_symbol_namespace_event(
            std::string const& name, bool call_for_past_events = false) const;

        future<bool> on_symbol_namespace_event(std::string const& name,
            bool call_for_past_events, hpx::id_type const& lco) const;

        future<bool> cancel_symbol_namespace_event(
            std::string const& name, hpx::id_type const& lco) const;

        /// \warning This function is for internal use only. It is dangerous and
        ///          may break your code if you use it.
        void update_cache_entry(naming::gid_type const& gid, gva const& gva,
            error_code& ec = throws);

        /// \warning This function is for internal use only. It is dangerous and
        ///          may break your code if you use it.
        void update_cache_entry(naming::gid_type const& gid,
            naming::address const& addr, std::uint64_t count = 0,
            std::uint64_t offset = 0, error_code& ec = throws)
        {
            gva const g(
                addr.locality_, addr.type_, count, addr.address_, offset);
            update_cache_entry(gid, g, ec);
        }

        /// \warning This function is for internal use only. It is dangerous and
        ///          may break your code if you use it.
        bool get_cache_entry(naming::gid_type const& gid, gva& gva,
            naming::gid_type& idbase, error_code& ec = throws) const;

        /// \warning This function is for internal use only. It is dangerous and
        ///          may break your code if you use it.
        void remove_cache_entry(
            naming::gid_type const& id, error_code& ec = throws) const;

        /// \warning This function is for internal use only. It is dangerous and
        ///          may break your code if you use it.
        void clear_cache(error_code& ec = throws) const;

        // Disable refcnt caching during shutdown
        void start_shutdown(error_code& ec = throws);

        /// start/stop migration of an object
        ///
        /// \returns Current locality and address of the object to migrate
        hpx::future<std::pair<hpx::id_type, naming::address>> begin_migration(
            hpx::id_type const& id);
        bool end_migration(hpx::id_type const& id);

        /// Commit the migration of an object: rebind its id to the new
        /// address and end the migration, atomically. Returns false if the
        /// id is not being migrated (anymore), if the address' locality is
        /// known to be lost, or if the address can't be bound. Throws
        /// hpx::error::bad_parameter for an invalid id or address.
        bool end_migration(hpx::id_type const& id, naming::address const& addr);

        /// End the migrations started by the given (lost) locality of the
        /// objects whose ids are managed by this locality.
        void end_migrations_of_locality(std::uint32_t locality_id);

        /// Check whether an object is marked as having migrated away.
        std::pair<bool, components::pinned_ptr> was_object_migrated(
            naming::gid_type const& gid,
            hpx::move_only_function<components::pinned_ptr()>&& f) const;

        /// Check the supplied LVA against the local migration state.
        std::pair<bool, components::pinned_ptr> was_object_migrated(
            naming::gid_type const& gid, naming::address_type lva,
            hpx::move_only_function<components::pinned_ptr()>&& f) const;

        /// Mark the given object as being migrated (if the object is unpinned).
        /// Delay migration until the object is unpinned otherwise.
        hpx::future<void> mark_as_migrated(naming::gid_type const& gid,
            hpx::move_only_function<std::pair<bool, hpx::future<void>>()>&& f,
            bool expect_to_be_marked_as_migrating);

        /// Mark the given object as migrated away from this locality, if
        /// \p lva is the address of its current instance here, and if \p f
        /// returns true. Returns whether the object was marked.
        ///
        /// \p f is called while the migration state is locked: it must not
        /// suspend. It isn't called for any other instance.
        bool mark_as_migrated(naming::gid_type const& gid,
            naming::address_type lva, hpx::move_only_function<bool()>&& f);

        /// Remove an object's migration record when its LVA is unavailable.
        void unmark_as_migrated(
            naming::gid_type const& gid, hpx::move_only_function<void()>&& f);

        /// Record the current LVA of an object which is resident again.
        ///
        /// \p f, if not empty, is called while the migration state is
        /// locked: it must not suspend, other than by yielding while it
        /// waits for a lock of the object (as in mark_as_migrated).
        void unmark_as_migrated(naming::gid_type const& gid_,
            naming::address_type lva, hpx::move_only_function<void()>&& f);

        // Pre-cache locality endpoints in hosted locality namespace. The
        // endpoints are taken by value and moved into the cache.
        void pre_cache_endpoints(std::vector<parcelset::endpoints_type>);
    };
    /// \endcond
}    // namespace hpx::agas

#include <hpx/config/warnings_suffix.hpp>
