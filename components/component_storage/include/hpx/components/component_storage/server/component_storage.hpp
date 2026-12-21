//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/components/component_storage/export_definitions.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::components::testing {

    /// The point at which the hook set by set_store_hook is called
    enum class store_stage
    {
        received,     ///< the storage doesn't have the data yet
        bound,        ///< the storage has the data, the id is bound to it
        confirming    ///< the storage is asked what became of the data
    };

    /// Install a function that is called on the locality of a component
    /// storage while it stores an object. For testing only: an exception thrown
    /// by the function is sent back instead of the answer of the storage. An
    /// empty function removes it.
    HPX_MIGRATE_TO_STORAGE_EXPORT void set_store_hook(
        hpx::function<void(store_stage)> hook);
}    // namespace hpx::components::testing

namespace hpx::components::server {

    ///////////////////////////////////////////////////////////////////////////
    // The credits component_storage::renew_credits has taken from AGAS. They
    // are wrapped as plain data: an action that returns gid_types hands them
    // to managed id_types of the caller, which would give them back when they
    // go away.
    struct renewed_credits
    {
        std::vector<naming::gid_type> gids;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // clang-format off
            ar & gids;
            // clang-format on
        }
    };

    // A copy of the data stored for a component, see
    // component_storage::get_data. The generation tells this entry apart from
    // a later one stored for the same id (see component_storage::store).
    struct stored_data
    {
        std::vector<char> data;
        std::uint64_t generation = 0;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // clang-format off
            ar & data & generation;
            // clang-format on
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Holds the serialized state of components. All of it is kept on the
    // locality this storage was created on, so it doesn't depend on any other
    // locality.
    //
    // For AGAS, a storage takes the place of a locality: a stored component is
    // bound to the storage (see component_host). It lives as long as there are
    // references to it, like any other component. If the last one goes away
    // while it is stored, AGAS asks the storage to delete it.
    //
    // The serialized state owns the global references (credits) of all managed
    // ids the component holds. So the objects it refers to stay alive while it
    // is stored. The re-created component takes them over, therefore the data
    // of one component must be de-serialized at most once. If the data is
    // deleted instead, the storage gives them back.
    //
    // Like a locality, a storage outlives the components living in it: each
    // stored component holds a reference to the storage, which is released
    // once the component is re-created or deleted.
    // The host has to be the first base class, see component_host.
    class HPX_MIGRATE_TO_STORAGE_EXPORT component_storage
      : public component_host
      , public component_base<component_storage>
    {
        using mutex_type = hpx::spinlock;

    public:
        using wrapping_type = component_base<component_storage>::wrapping_type;
        using type_holder = component_storage;
        using base_type_holder = component_host;

        component_storage() = default;

        component_storage(component_storage const&) = delete;
        component_storage(component_storage&&) = delete;
        component_storage& operator=(component_storage const&) = delete;
        component_storage& operator=(component_storage&&) = delete;

        // Gives back the references held by the data still stored here. This
        // only happens at shutdown, as stored components keep it alive.
        ~component_storage();

        // Store the given data and make the id refer to this storage. This is
        // the last step of the migration of a component to this storage. The
        // data owns the given credits. The attempt identifies this call for
        // confirm_store, zero if that isn't used.
        naming::gid_type store(std::vector<char> const&,
            std::vector<naming::gid_type> const&, hpx::id_type,
            naming::address const&, std::uint64_t attempt);

        // Find out what became of a call to store whose answer was lost.
        // Returns true if the data is stored here and the id is bound to this
        // storage. Returns false if it isn't, a call that arrives only later
        // is refused then. The credits belong to the caller in this case.
        bool confirm_store(naming::gid_type const& id, std::uint64_t attempt);

        // The same, for data which owns no credits (no managed ids)
        naming::gid_type migrate_to_here(
            std::vector<char> const&, hpx::id_type, naming::address const&);

        // Return the data stored for the given id and remove it, after the
        // component was re-created from it. The storage gives back the credits
        // of the data, which it has renewed before (see renew_credits). A
        // non-zero generation removes the data only if it is still the entry
        // of that generation (see get_data): the re-created component may have
        // been stored here again meanwhile, and that entry has to stay. Returns
        // nothing then.
        std::vector<char> migrate_from_here(
            naming::gid_type const&, std::uint64_t generation);

        // Delete a stored component without re-creating it. The references
        // owned by its data are given back. AGAS invokes this once there are
        // no references to the component anymore (see component_host).
        void destroy_component(
            naming::gid_type const& gid, naming::address const& addr) override;

        // Return a copy of the data stored for the given id, with the
        // generation of its entry.
        stored_data get_data(naming::gid_type const&) const;

        // Take the credits of the data stored for the given id once more from
        // AGAS, and return them. A re-creation calls this right before it
        // de-serializes the data, as the managed ids of that copy own the
        // credits of the data then. The re-creation gives back those of the
        // returned credits that no loaded id owns.
        renewed_credits renew_credits(naming::gid_type const&) const;

        // Return the number of stored components.
        std::size_t size() const;

        // Returns a number that identifies one call to store, it is never zero
        // and differs between all localities.
        static std::uint64_t next_store_attempt() noexcept;

        // Gives back the given credits to AGAS. The storage does this for the
        // data it drops, and the caller of store for data the storage refused.
        static void return_credits(
            std::vector<naming::gid_type> const& credits) noexcept;

        HPX_DEFINE_COMPONENT_ACTION(component_storage, store)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, confirm_store)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, migrate_to_here)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, migrate_from_here)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, get_data)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, renew_credits)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, size)

    private:
        struct entry
        {
            std::vector<char> data;
            std::vector<naming::gid_type> credits;    // owned by data

            // keeps this storage alive while the component is stored here
            hpx::id_type host;

            // tells this entry apart from a later one for the same id
            std::uint64_t generation = 0;

            // the call to store that added this entry, and what it binds the
            // id to (see confirm_store)
            std::uint64_t attempt = 0;
            naming::address addr = {};
        };

        entry extract(naming::gid_type const& id, char const* function);

        mutable mutex_type mtx_;
        std::map<naming::gid_type, entry> data_;

        // The generation of the entry stored last, guarded by mtx_. Starts
        // with 1 for the first entry, 0 means 'any' (see migrate_from_here).
        std::uint64_t last_generation_ = 0;

        // The calls to store that are binding their id right now, and those
        // that confirm_store has given up before they arrived. Both guarded
        // by mtx_.
        std::set<std::uint64_t> binding_;
        std::set<std::uint64_t> abandoned_;
        hpx::condition_variable_any binding_done_;
    };
}    // namespace hpx::components::server

#include <hpx/config/warnings_suffix.hpp>

HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::store_action,
    component_storage_store_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::confirm_store_action,
    component_storage_confirm_store_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::migrate_to_here_action,
    component_storage_migrate_component_to_here_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::migrate_from_here_action,
    component_storage_migrate_component_from_here_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::get_data_action,
    component_storage_get_data_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::renew_credits_action,
    component_storage_renew_credits_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::size_action,
    component_storage_size_action)
