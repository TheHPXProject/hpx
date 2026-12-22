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
#include <optional>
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

    // The serialized state of a component. Copies share the bytes, also with
    // the storage if it is on the same locality. So there is only read access
    // to them: nobody can change the state of a stored component this way.
    class component_data
    {
        using buffer_type = serialization::serialize_buffer<char>;

    public:
        using value_type = char;

        component_data() = default;

        // Takes over the given bytes without copying them. The buffer's
        // deleter holds the vector: moving a vector doesn't move its bytes,
        // and they are freed with the deleter once nobody uses them anymore.
        explicit component_data(std::vector<char>&& data)
        {
            char* const begin = data.data();
            std::size_t const size = data.size();
            bytes_ = buffer_type(begin, size, buffer_type::take,
                [data = HPX_MOVE(data)](char*) noexcept {});
        }

        [[nodiscard]] char const* data() const noexcept
        {
            return bytes_.data();
        }

        [[nodiscard]] std::size_t size() const noexcept
        {
            return bytes_.size();
        }

        // needed for reading the bytes with an input_archive
        [[nodiscard]] char const& operator[](std::size_t idx) const
        {
            return bytes_[idx];
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // clang-format off
            ar & bytes_;
            // clang-format on
        }

        buffer_type bytes_;
    };

    // The data stored for a component, see component_storage::get_data. The
    // generation tells this entry apart from a later one stored for the same id
    // (see component_storage::store).
    struct stored_data
    {
        component_data data;
        std::uint64_t generation = 0;
    };

    // Describes the data stored for a component, see
    // component_storage::get_info.
    struct stored_info
    {
        // The actual type of the component. The number may be a different one
        // in another run of the application.
        naming::component_type type =
            to_int(hpx::components::component_enum_type::invalid);

        // Where the data holds global ids, see
        // serialization::detail::saved_gid_types. Not known for data that was
        // stored with migrate_to_here.
        std::optional<std::vector<std::uint64_t>> id_positions;

        // The generation of the entry. The component may be re-created and
        // stored again at any time: this describes the bytes returned by
        // get_data only if both have the same generation.
        std::uint64_t generation = 0;

        // Not needed for a struct like this one, but MSVC with C++ modules
        // doesn't count its members correctly, see #8867.
        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // clang-format off
            ar & type & id_positions & generation;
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
        // data owns the given credits, and holds global ids at the given
        // positions (see stored_info). The address is the one the component
        // had last, with its actual type. The attempt identifies this call for
        // confirm_store, zero if that isn't used.
        naming::gid_type store(component_data data,
            std::vector<naming::gid_type> credits,
            std::optional<std::vector<std::uint64_t>> id_positions,
            hpx::id_type const& id, naming::address const& current_lva,
            std::uint64_t attempt);

        // Find out what became of a call to store whose answer was lost.
        // Returns true if the data is stored here and the id is bound to this
        // storage. Returns false if it isn't, a call that arrives only later
        // is refused then. The credits belong to the caller in this case.
        bool confirm_store(naming::gid_type const& id, std::uint64_t attempt);

        // The same, for data which owns no credits (no managed ids). It is not
        // known whether the data holds unmanaged ids.
        naming::gid_type migrate_to_here(
            std::vector<char> data, hpx::id_type, naming::address const&);

        // Return the data stored for the given id and remove it. The storage
        // gives back the credits of the data. If this fails, the data is still
        // stored here.
        std::vector<char> migrate_from_here(naming::gid_type const&);

        // Remove the data stored for the given id, after the component was
        // re-created from it. The storage gives back the credits of the data,
        // which it has renewed before (see renew_credits). This removes only
        // the entry of the given generation (see get_data): the re-created
        // component may have been stored here again meanwhile, and that entry
        // has to stay. Returns whether the entry was removed.
        bool remove_data(naming::gid_type const&, std::uint64_t generation);

        // Delete a stored component without re-creating it. The references
        // owned by its data are given back. AGAS invokes this once there are
        // no references to the component anymore (see component_host).
        void destroy_component(
            naming::gid_type const& gid, naming::address const& addr) override;

        // Return the data stored for the given id, with the generation of its
        // entry.
        stored_data get_data(naming::gid_type const&) const;

        // Describe the data stored for the given id.
        stored_info get_info(naming::gid_type const&) const;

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
        HPX_DEFINE_COMPONENT_ACTION(component_storage, remove_data)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, get_data)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, get_info)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, renew_credits)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, size)

    private:
        struct entry
        {
            // Immutable and shared: it can be handed out while holding the
            // lock without copying it.
            component_data data;
            std::vector<naming::gid_type> credits;    // owned by data

            // Describes data. The generation tells this entry apart from a
            // later one for the same id.
            stored_info info;

            // keeps this storage alive while the component is stored here
            hpx::id_type host;

            // The call to store that added this entry, what it binds the id
            // to, and whether AGAS has confirmed that (see confirm_store)
            std::uint64_t attempt = 0;
            naming::address addr = {};
            bool bound = false;
        };

        entry extract(naming::gid_type const& id, char const* function);

        mutable mutex_type mtx_;
        std::map<naming::gid_type, entry> data_;

        // The generation of the entry stored last, guarded by mtx_. Starts
        // with 1 for the first entry.
        std::uint64_t last_generation_ = 0;

        // The calls to store that are binding their id right now, and those
        // that confirm_store has given up before they arrived. Both guarded
        // by mtx_. A call given up may arrive at any time, so its number is
        // kept until then. This happens only if a message was lost.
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
    hpx::components::server::component_storage::remove_data_action,
    component_storage_remove_data_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::get_data_action,
    component_storage_get_data_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::get_info_action,
    component_storage_get_info_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::renew_credits_action,
    component_storage_renew_credits_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::size_action,
    component_storage_size_action)
