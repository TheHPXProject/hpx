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
#include <hpx/modules/checkpoint_base.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/components/component_storage/export_definitions.hpp>
#include <hpx/components/component_storage/server/storage_checkpoint.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <type_traits>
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

    /// Install a function that is called on the locality of a component
    /// storage at the end of bind_restored, before its changes are committed.
    /// For testing only: an exception thrown by the function is sent back
    /// instead of the answer of the storage. An empty function removes it.
    HPX_MIGRATE_TO_STORAGE_EXPORT void set_restore_hook(
        hpx::function<void()> hook);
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
            ar & gids;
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

        // For passing the bytes on without copying them. They must not be
        // changed through this.
        [[nodiscard]] serialization::serialize_buffer<char> const& buffer()
            const noexcept
        {
            return bytes_;
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & bytes_;
        }

        buffer_type bytes_;
    };

    // The data stored for a component, see component_storage::get_data. The
    // generation tells this entry apart from a later one stored for the same id
    // (see component_storage::store). The type is the actual type of the
    // component, like stored_info::type.
    struct stored_data
    {
        component_data data;
        std::uint64_t generation = 0;
        naming::component_type type =
            to_int(hpx::components::component_enum_type::invalid);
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
            ar & type & id_positions & generation;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Holds the serialized state of components. All of it is kept on the
    // locality the storage lives on, so it doesn't depend on any other
    // locality. A storage is migratable itself: it can be moved to another
    // locality with all it holds, the stored components stay bound to it.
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
      , public migration_support<component_base<component_storage>>
    {
        using mutex_type = hpx::spinlock;
        using base_type = migration_support<component_base<component_storage>>;

    public:
        using wrapping_type = base_type::wrapping_type;
        using type_holder = component_storage;
        using base_type_holder = component_host;

        component_storage() = default;

        // Holds the components of the given checkpoint (see take_checkpoint),
        // but none of them is bound to an id yet, see bind_restored.
        explicit component_storage(storage_checkpoint restored);

        // A migration and hpx::util::restore_checkpoint create the new
        // instance this way, from a temporary one they have de-serialized (or
        // from the old instance, for a migration on the same locality).
        component_storage(component_storage&& rhs);

        component_storage(component_storage const&) = delete;
        component_storage& operator=(component_storage const&) = delete;
        component_storage& operator=(component_storage&&) = delete;

        // Gives back the references held by the data still stored here. This
        // only happens at shutdown, as stored components keep it alive, or
        // after a migration: then the new instance owns them.
        ~component_storage();

        // A storage is saved with a checkpoint of its own (see
        // take_checkpoint), not as a part of the checkpoint of another one:
        // the ids in the data of its entries aren't found by saving it like
        // any other component.
        static constexpr bool supports_checkpoint() noexcept
        {
            return false;
        }

        // After a migration: the stored components keep the new instance
        // alive (see entry::host).
        void on_migrated();

        // Both bases have these: AGAS calls the storage as a component_host
        // (see component_host::pin), it is pinned as a migratable component.
        // The hooks of the actions are those of a migratable component, too.
        bool pin() override
        {
            return base_type::pin();
        }
        bool unpin() override
        {
            return base_type::unpin();
        }
        [[nodiscard]] std::uint32_t pin_count() const override
        {
            return base_type::pin_count();
        }
        using base_type::decorate_action;
        using base_type::decorates_action;
        using base_type::supports_migration;
        using base_type::was_object_migrated;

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

        // Returns everything that is needed to re-create the stored
        // components, also in another run of the application: the components
        // themselves, and those they refer to, directly or through others.
        // Nothing changes for any of them, they stay stored or go on living.
        //
        // This must not be called from an action of a component that has to be
        // saved, as it waits for the running actions of living components (see
        // save_component). Each component is saved consistently, but not all of
        // them at the same time: if their states have to match, nothing must
        // change them meanwhile.
        storage_checkpoint take_checkpoint() const;

        // This is what a migration saves: everything this storage holds, as
        // it is, with the credits. A checkpoint saves what take_checkpoint
        // returns instead (no credits, but also the components the stored ones
        // refer to): hpx::util::save_checkpoint and restore_checkpoint do so
        // for the client (see its tag_invoke overloads). Saving the server
        // itself into a checkpoint would save the credits, it is refused.
        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            if (ar.template try_get_extra_data<util::checkpointing_tag>() !=
                nullptr)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "component_storage::serialize",
                    "a component_storage is saved to a checkpoint through its "
                    "client, not as a server object");
            }
            if constexpr (std::is_same_v<Archive,
                              serialization::output_archive>)
            {
                save_migrated(ar);
            }
            else
            {
                load_migrated(ar);
            }
        }

        // Restoring a checkpoint takes two steps, so that components that
        // refer to each other can be restored in several storages at once:
        // first each storage allocates new ids for the components it has
        // restored, then each of them replaces the ids in the data of its
        // components, using the ids of all of them. A storage on its own can
        // use the client's bind_restored, which does both.
        //
        // This is the first step: binds a new id to each restored component,
        // which is stored here afterwards, but can't be re-created yet. Returns
        // the new ids, with the ids the components had when they were saved as
        // the keys. The components live as long as there are references to
        // them, like any other component: they are deleted once the returned
        // ids go away, unless other components refer to them by then.
        restored_ids allocate_restored();

        // Returns the ids the restored components refer to that the given ids
        // don't translate. bind_restored fails if there are any. A locality
        // that had an explicit name is translated to the locality with that
        // name in this run, and the console to the console of this run, if
        // they aren't given.
        std::vector<external_reference> untranslated(
            restored_ids const& translations) const;

        // The second step: replaces the ids in the data of the components
        // allocate_restored has bound, using the given translations, and
        // takes credits for the managed ones. Those have to be managed ids
        // as well. The given ids include those returned by allocate_restored
        // (of all storages restored together), and those of everything else
        // the components refer to that isn't part of the checkpoint (see
        // storage_checkpoint::external), except the console and the
        // localities found by their names (see untranslated). Each reference
        // refers to the given id afterwards, nothing refers to the saved ids
        // anymore. If one of them can't be translated, nothing changes. The
        // components can be re-created afterwards, e.g. with
        // migrate_from_storage.
        void bind_restored(restored_ids const& translations);

        // A restore attempt failed after allocate_restored handed out the
        // given ids (for this storage): release the credits that bind_restored
        // took for the entries this attempt has committed. The entries stay
        // until the caller drops its ids as usual; AGAS then asks this storage
        // to delete the components (see destroy_component), which removes
        // their entries and unbinds their ids.
        void abort_restored(std::vector<naming::gid_type> const& ids);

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
        HPX_DEFINE_COMPONENT_ACTION(component_storage, allocate_restored)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, untranslated)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, bind_restored)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, abort_restored)
        HPX_DEFINE_COMPONENT_ACTION(component_storage, take_checkpoint)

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

        // A restored component that allocate_restored has bound to an id. Its
        // data still holds the saved ids.
        struct pending_entry
        {
            saved_component saved;
            naming::component_type type;

            // keeps this storage alive while the component is stored here
            hpx::id_type host;
        };

        entry extract(naming::gid_type const& id, char const* function);

        void set_restored(storage_checkpoint&& restored);

        // the state of this storage, for a migration
        void save_migrated(serialization::output_archive& ar) const;
        void load_migrated(serialization::input_archive& ar);

        mutable mutex_type mtx_;
        std::map<naming::gid_type, entry> data_;

        // What a restored storage holds before and after allocate_restored,
        // guarded by mtx_. The keys are the new ids, without credits.
        std::optional<storage_checkpoint> restored_;
        std::vector<external_reference> restored_external_;
        std::map<naming::gid_type, pending_entry> pending_;

        // Whether allocate_restored runs, guarded by mtx_. It has taken the
        // restored components out of restored_ then, and puts them into
        // pending_ one by one.
        bool allocating_ = false;

        // Whether this storage holds restored components that aren't bound
        // yet (see bind_restored). It can't be saved or migrated then, those
        // would be missing. Needs mtx_ to be locked.
        [[nodiscard]] bool holds_unbound_restored() const noexcept
        {
            return restored_ || allocating_ || !pending_.empty();
        }

        // The generation of the entry stored last, guarded by mtx_. Starts
        // with 1 for the first entry.
        std::uint64_t last_generation_ = 0;

        // The calls to store that run right now, guarded by mtx_. There are
        // none while this storage migrates, as they pin it.
        std::set<std::uint64_t> running_;
        hpx::condition_variable_any store_done_;

        // The calls to store that failed before they added an entry. They
        // won't come again, confirm_store removes them. Guarded by mtx_.
        std::set<std::uint64_t> failed_;

        // The calls to store that confirm_store has given up before they
        // arrived, guarded by mtx_. The number is removed if the call arrives
        // after all. Otherwise it is kept on purpose for as long as the storage
        // lives: nobody knows when the call can't arrive anymore, and it must
        // be refused then. This is one number for each message that was lost.
        std::set<std::uint64_t> abandoned_;

        // Whether the credits in data_ belong to this instance. Not yet for
        // one that a migration has de-serialized: the old instance owns them
        // until on_migrated, and keeps them if the migration fails before
        // (see the destructor).
        bool owns_credits_ = true;
    };
}    // namespace hpx::components::server

namespace hpx::traits {

    // the ids whose credits were renewed (std::vector<naming::gid_type>
    // answers false)
    template <>
    struct needs_preprocessing<hpx::components::server::renewed_credits>
      : std::false_type
    {
    };

    // the serialized state as a block of bytes (which makes stored_data,
    // whose members are saved one by one, answer false as well)
    template <>
    struct needs_preprocessing<hpx::components::server::component_data>
      : std::false_type
    {
    };

    // numbers
    template <>
    struct needs_preprocessing<hpx::components::server::stored_info>
      : std::false_type
    {
    };
}    // namespace hpx::traits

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
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::allocate_restored_action,
    component_storage_allocate_restored_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::untranslated_action,
    component_storage_untranslated_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::bind_restored_action,
    component_storage_bind_restored_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::abort_restored_action,
    component_storage_abort_restored_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::component_storage::take_checkpoint_action,
    component_storage_take_checkpoint_action)
