//  Copyright (c) 2011 Bryce Adelstein-Lelbach
//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/components_base/pinned_ptr.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

// FIXME: this is pulled from the main library
namespace hpx::detail {

    HPX_CXX_EXPORT HPX_EXPORT naming::gid_type get_next_id(
        std::size_t count = 1);
}    // namespace hpx::detail

namespace hpx::agas {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT bool is_console();
    HPX_CXX_EXPORT HPX_EXPORT bool is_connecting(
        naming::gid_type const& locality = naming::invalid_gid);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT bool register_name(launch::sync_policy,
        std::string const& name, naming::gid_type const& gid,
        error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT bool register_name(launch::sync_policy,
        std::string const& name, hpx::id_type const& id,
        error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<bool> register_name(
        std::string const& name, hpx::id_type const& id);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::id_type unregister_name(
        launch::sync_policy, std::string const& name, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<hpx::id_type> unregister_name(
        std::string const& name);

    /// Remove \p name only if it is still bound to \p expected.
    /// The comparison uses the GID's identity, ignoring credit bits. The
    /// comparison and removal are one atomic symbol-namespace operation.
    /// Returns true when the binding was removed and false when it was absent
    /// or bound to a different GID.
    HPX_CXX_EXPORT HPX_EXPORT hpx::future<bool> unregister_name(
        std::string const& name, hpx::id_type const& expected);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::id_type resolve_name(
        launch::sync_policy, std::string const& name, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<hpx::id_type> resolve_name(
        std::string const& name);

    /// \brief Return the explicit name of the given locality.
    ///
    /// The name the locality was started with (hpx.locality_name), as AGAS
    /// knows it, also if the locality can't be reached anymore. Unlike
    /// \a hpx::get_locality_name(hpx::id_type const&), this doesn't fall back
    /// to the name of the locality's host.
    ///
    /// \param locality  The id of the locality
    /// \param ec        [in,out] this represents the error status on exit, if
    ///                  this is pre-initialized to \a hpx#throws the function
    ///                  will throw on error instead.
    ///
    /// \returns The explicit name, an empty string if the locality has none.
    HPX_CXX_EXPORT HPX_EXPORT std::string get_locality_name(launch::sync_policy,
        hpx::id_type const& locality, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::future<std::uint32_t> get_num_localities(
        naming::component_type type = naming::component_invalid);

    HPX_CXX_EXPORT HPX_EXPORT std::uint32_t get_num_localities(
        launch::sync_policy, naming::component_type type,
        error_code& ec = throws);

    HPX_CXX_EXPORT inline std::uint32_t get_num_localities(
        launch::sync_policy, error_code& ec = throws)
    {
        return hpx::agas::get_num_localities(
            launch::sync, naming::component_invalid, ec);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT std::string get_component_type_name(
        naming::component_type type, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::future<std::vector<std::uint32_t>>
    get_num_threads();

    HPX_CXX_EXPORT HPX_EXPORT std::vector<std::uint32_t> get_num_threads(
        launch::sync_policy, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::future<std::uint32_t>
    get_num_overall_threads();

    HPX_CXX_EXPORT HPX_EXPORT std::uint32_t get_num_overall_threads(
        launch::sync_policy, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT std::uint32_t get_locality_id(
        error_code& ec = throws);

    HPX_CXX_EXPORT inline hpx::naming::gid_type get_locality()
    {
        return naming::get_gid_from_locality_id(get_locality_id());
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT std::vector<std::uint32_t> get_all_locality_ids(
        naming::component_type type, error_code& ec = throws);

    HPX_CXX_EXPORT inline std::vector<std::uint32_t> get_all_locality_ids(
        error_code& ec = throws)
    {
        return get_all_locality_ids(naming::component_invalid, ec);
    }

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_NETWORKING)
    /// Return the endpoints of the given locality, or nullptr if it can't be
    /// resolved (the error is reported through \a ec). The endpoints are
    /// shared with the AGAS cache, whose entry may be erased concurrently
    /// once the locality disconnects: the returned pointer keeps them alive.
    HPX_CXX_EXPORT HPX_EXPORT std::shared_ptr<parcelset::endpoints_type const>
    resolve_locality(naming::gid_type const& gid, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT void remove_resolved_locality(
        naming::gid_type const& gid);
#endif

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT bool is_local_address_cached(
        naming::gid_type const& gid, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT bool is_local_address_cached(
        naming::gid_type const& gid, naming::address& addr,
        error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT bool is_local_address_cached(
        naming::gid_type const& gid, naming::address& addr,
        std::pair<bool, components::pinned_ptr>& r,
        hpx::move_only_function<std::pair<bool, components::pinned_ptr>(
            naming::address const&)>&& f,
        error_code& ec = throws);

    HPX_CXX_EXPORT inline bool is_local_address_cached(
        hpx::id_type const& id, error_code& ec = throws)
    {
        return is_local_address_cached(id.get_gid(), ec);
    }

    HPX_CXX_EXPORT inline bool is_local_address_cached(
        hpx::id_type const& id, naming::address& addr, error_code& ec = throws)
    {
        return is_local_address_cached(id.get_gid(), addr, ec);
    }

    HPX_CXX_EXPORT inline bool is_local_address_cached(hpx::id_type const& id,
        naming::address& addr, std::pair<bool, components::pinned_ptr>& r,
        hpx::move_only_function<std::pair<bool, components::pinned_ptr>(
            naming::address const&)>&& f,
        error_code& ec = throws)
    {
        return is_local_address_cached(id.get_gid(), addr, r, HPX_MOVE(f), ec);
    }

    HPX_CXX_EXPORT HPX_EXPORT void update_cache_entry(
        naming::gid_type const& gid, naming::address const& addr,
        std::uint64_t count = 0, std::uint64_t offset = 0,
        error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT bool is_local_lva_encoded_address(
        naming::gid_type const& gid);

    HPX_CXX_EXPORT inline bool is_local_lva_encoded_address(
        hpx::id_type const& id)
    {
        return is_local_lva_encoded_address(id.get_gid());
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::future_or_value<naming::address>
    resolve_async(hpx::id_type const& id);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<naming::address> resolve(
        hpx::id_type const& id);

    HPX_CXX_EXPORT HPX_EXPORT naming::address resolve(
        launch::sync_policy, hpx::id_type const& id, error_code& ec = throws);

    // Returns false if no address is available right now: the id is unknown, or
    // the object is being migrated. This doesn't wait for the migration to end
    // (unless networking is disabled), resolve does.
    HPX_CXX_EXPORT HPX_EXPORT bool resolve_local(naming::gid_type const& gid,
        naming::address& addr, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT bool resolve_cached(
        naming::gid_type const& gid, naming::address& addr);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<bool> bind(
        naming::gid_type const& gid, naming::address const& addr,
        std::uint32_t locality_id);

    HPX_CXX_EXPORT HPX_EXPORT bool bind(launch::sync_policy,
        naming::gid_type const& gid, naming::address const& addr,
        std::uint32_t locality_id, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<bool> bind(
        naming::gid_type const& gid, naming::address const& addr,
        naming::gid_type const& locality_);

    HPX_CXX_EXPORT HPX_EXPORT bool bind(launch::sync_policy,
        naming::gid_type const& gid, naming::address const& addr,
        naming::gid_type const& locality_, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<naming::address> unbind(
        naming::gid_type const& gid, std::uint64_t count = 1);

    HPX_CXX_EXPORT HPX_EXPORT naming::address unbind(launch::sync_policy,
        naming::gid_type const& gid, std::uint64_t count = 1,
        error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    // helper functions allowing to locally bind and unbind a GID to a given
    // address
    HPX_CXX_EXPORT HPX_EXPORT bool bind_gid_local(naming::gid_type const& gid,
        naming::address const& addr, error_code& ec = throws);
    HPX_CXX_EXPORT HPX_EXPORT void unbind_gid_local(
        naming::gid_type const& gid, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT bool bind_range_local(naming::gid_type const& gid,
        std::size_t count, naming::address const& addr, std::size_t offset,
        error_code& ec = throws);
    HPX_CXX_EXPORT HPX_EXPORT void unbind_range_local(
        naming::gid_type const& gid, std::size_t count,
        error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT void garbage_collect_non_blocking(
        error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT void garbage_collect(error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Invoke an asynchronous garbage collection step on the given target
    ///        locality.
    HPX_CXX_EXPORT HPX_EXPORT void garbage_collect_non_blocking(
        hpx::id_type const& id, error_code& ec = throws);

    /// \brief Invoke a synchronous garbage collection step on the given target
    ///        locality.
    HPX_CXX_EXPORT HPX_EXPORT void garbage_collect(
        hpx::id_type const& id, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Return an id_type referring to the console locality.
    HPX_CXX_EXPORT HPX_EXPORT hpx::id_type get_console_locality(
        error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT naming::gid_type get_next_id(
        std::size_t count, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT void decref(naming::gid_type const& id,
        std::int64_t credits, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::future_or_value<std::int64_t> incref(
        naming::gid_type const& gid, std::int64_t credits,
        hpx::id_type const& keep_alive = hpx::invalid_id);

    HPX_CXX_EXPORT HPX_EXPORT std::int64_t incref(launch::sync_policy,
        naming::gid_type const& gid, std::int64_t credits = 1,
        hpx::id_type const& keep_alive = hpx::invalid_id,
        error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT std::int64_t replenish_credits(
        naming::gid_type& gid);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::future_or_value<id_type> get_colocation_id(
        hpx::id_type const& id);

    HPX_CXX_EXPORT HPX_EXPORT hpx::id_type get_colocation_id(
        launch::sync_policy, hpx::id_type const& id, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT hpx::future<hpx::id_type>
    on_symbol_namespace_event(
        std::string const& name, bool call_for_past_events);

    /// Register the given LCO as a listener for a symbol namespace event.
    ///
    /// The LCO is triggered with the global id that is bound to \a name. In
    /// contrast to the overload above, the caller owns the promise that belongs
    /// to the LCO, so it can give up waiting for the name with
    /// \a cancel_symbol_namespace_event.
    ///
    /// \param name [in] The global name to listen for.
    /// \param call_for_past_events [in] Trigger the LCO right away if the name
    ///             is already bound.
    /// \param lco  [in] The id of the LCO to trigger, for instance the id of a
    ///             \a hpx::distributed::promise<hpx::id_type, naming::gid_type>.
    ///
    /// \returns A future instance encapsulating whether the request succeeded.
    ///          It becomes ready without waiting for the name to be bound.
    HPX_CXX_EXPORT HPX_EXPORT hpx::future<bool> on_symbol_namespace_event(
        std::string const& name, bool call_for_past_events,
        hpx::id_type const& lco);

    ///////////////////////////////////////////////////////////////////////////
    /// Cancel a pending listener for the given symbol namespace event.
    ///
    /// Removes the listener identified by \a name and \a lco if it is still
    /// pending. A listener that has already been triggered or cancelled is not
    /// affected.
    ///
    /// \param name [in] The global name the listener was registered for.
    /// \param lco  [in] The id of the LCO that was registered as the listener.
    ///
    /// \returns A future instance encapsulating whether a pending listener was
    ///          removed.
    ///
    /// \note Cancelling doesn't complete the LCO. A promise whose id was
    ///       retrieved is not broken by its destructor, and its LCO is released
    ///       only once its shared state is completed. If the returned future
    ///       holds \a true, this subscription doesn't trigger the LCO anymore,
    ///       so the caller has to complete the promise itself, for instance
    ///       with an exception. Otherwise the LCO is leaked. Use a separate
    ///       promise for each subscription, as another pending subscription
    ///       of the same LCO would still trigger it.
    HPX_CXX_EXPORT HPX_EXPORT hpx::future<bool> cancel_symbol_namespace_event(
        std::string const& name, hpx::id_type const& lco);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT
        hpx::future<std::pair<hpx::id_type, naming::address>>
        begin_migration(hpx::id_type const& id);

    HPX_CXX_EXPORT HPX_EXPORT bool end_migration(hpx::id_type const& id);

    /// Commit the migration of the given object: rebind its id to the new
    /// address \a addr (on the locality addr.locality_) and end the
    /// migration, atomically, on the locality managing the id. Returns false
    /// and leaves the binding as it is if the id is not being migrated
    /// anymore (e.g. because the locality the migration was started from was
    /// considered lost meanwhile), if the locality given by the address is
    /// known to be lost, or if AGAS refuses to bind the address (e.g. an
    /// invalid component type). The migration is still in progress in the
    /// latter two cases, the caller ends it. Throws hpx::error::bad_parameter
    /// if \a id is invalid or if \a addr is (e.g. it names no locality), as
    /// the other AGAS functions do for invalid arguments.
    HPX_CXX_EXPORT HPX_EXPORT bool end_migration(
        hpx::id_type const& id, naming::address const& addr);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<void> mark_as_migrated(
        naming::gid_type const& gid,
        hpx::move_only_function<std::pair<bool, hpx::future<void>>()>&& f,
        bool expect_to_be_marked_as_migrating);

    /// Mark the given object as migrated away from this locality, but only if
    /// \a lva is the address of its current instance here, and if \a f returns
    /// true. The function \a f is called while the migration state is locked, it
    /// must not suspend. It isn't called if the object has another instance here
    /// (or none): that one stays usable. Returns whether the object was marked.
    HPX_CXX_EXPORT HPX_EXPORT bool mark_as_migrated(naming::gid_type const& gid,
        naming::address_type lva, hpx::move_only_function<bool()>&& f);

    HPX_CXX_EXPORT HPX_EXPORT std::pair<bool, components::pinned_ptr>
    was_object_migrated(naming::gid_type const& gid,
        hpx::move_only_function<components::pinned_ptr()>&& f);

    /// Check migration and the current local address before invoking \a f.
    HPX_CXX_EXPORT HPX_EXPORT std::pair<bool, components::pinned_ptr>
    was_object_migrated(naming::gid_type const& gid, naming::address_type lva,
        hpx::move_only_function<components::pinned_ptr()>&& f);

    HPX_CXX_EXPORT HPX_EXPORT void unmark_as_migrated(
        naming::gid_type const& gid, hpx::move_only_function<void()>&& f);

    /// Record the current local address while completing migration with \a f.
    HPX_CXX_EXPORT HPX_EXPORT void unmark_as_migrated(
        naming::gid_type const& gid, naming::address_type lva,
        hpx::move_only_function<void()>&& f);

    HPX_CXX_EXPORT HPX_EXPORT hpx::future<std::map<std::string, hpx::id_type>>
    find_symbols(std::string const& pattern = "*");

    HPX_CXX_EXPORT HPX_EXPORT std::map<std::string, hpx::id_type> find_symbols(
        hpx::launch::sync_policy, std::string const& pattern = "*");

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT naming::component_type register_factory(
        std::uint32_t prefix, std::string const& name, error_code& ec = throws);

    HPX_CXX_EXPORT HPX_EXPORT naming::component_type get_component_id(
        std::string const& name, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT void destroy_component(
        naming::gid_type const& gid, naming::address const& addr);

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_NETWORKING)
    HPX_CXX_EXPORT HPX_EXPORT void route(parcelset::parcel&& p,
        hpx::function<void(std::error_code const&, parcelset::parcel const&)>&&
            f,
        threads::thread_priority local_priority =
            threads::thread_priority::default_);
#endif

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT naming::address_type get_primary_ns_lva();
    HPX_CXX_EXPORT HPX_EXPORT naming::address_type get_symbol_ns_lva();
    HPX_CXX_EXPORT HPX_EXPORT naming::address_type get_runtime_support_lva();

    ///////////////////////////////////////////////////////////////////////////
    // initialize AGAS interface function wrappers
    HPX_CXX_EXPORT struct agas_interface_functions& agas_init();
}    // namespace hpx::agas

#include <hpx/config/warnings_suffix.hpp>
