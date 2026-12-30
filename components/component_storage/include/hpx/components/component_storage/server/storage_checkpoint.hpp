//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/component_storage/export_definitions.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::components::server {

    ///////////////////////////////////////////////////////////////////////////
    // What a checkpoint of a component_storage consists of (see
    // component_storage::take_checkpoint). None of the ids owns credits: a
    // checkpoint can be kept, copied, or dropped at any time. It is meant to be
    // used in another run of the application as well, so nothing in it relies
    // on numbers that may be different there.

    // A component that is part of the checkpoint
    struct saved_component
    {
        // the type of the component, as registered with AGAS
        std::string type_name;

        // the id it had when it was saved
        naming::gid_type id;

        // Its serialized state, and where that holds global ids (see
        // serialization::detail::saved_gid_types). Those may still have the
        // credits they had, which have to be ignored.
        serialization::serialize_buffer<char> data;
        std::vector<std::uint64_t> id_positions;
    };

    // Something a saved component refers to that isn't part of the checkpoint.
    // Before the component can be re-created, the id has to be translated.
    struct external_reference
    {
        naming::gid_type id;

        // Empty for a locality, or if the id couldn't be resolved
        std::string type_name = {};

        // This is a locality.
        bool is_locality = false;

        // This is the locality of the console: it is translated to the
        // console of the restoring application, unless another locality has
        // its explicit name there (see locality_name).
        bool is_console = false;

        // The explicit name of the locality (hpx.locality_name), empty if it
        // had none. It is translated to the locality with that name in the
        // restoring application, unless bind_restored is given a translation.
        std::string locality_name = {};
    };

    // What the reference stands for, for error messages, e.g. "the locality
    // named 'model', no locality has that name now"
    HPX_MIGRATE_TO_STORAGE_EXPORT std::string describe(
        external_reference const& e);

    struct storage_checkpoint
    {
        // Has to change with every change of the format
        static constexpr std::uint32_t current_version = 2;

        std::uint32_t version = current_version;
        std::vector<saved_component> components;
        std::vector<external_reference> external;
    };
}    // namespace hpx::components::server

namespace hpx::traits {

    // Both element types are saved member by member and answer false (ids
    // without credits, strings, a block of bytes, numbers); they are complete
    // here, unlike the elements the vector's own answer has to allow for.
    // This makes storage_checkpoint answer false as well.
    template <typename Allocator>
    struct needs_preprocessing<
        std::vector<hpx::components::server::saved_component, Allocator>>
      : std::false_type
    {
    };

    template <typename Allocator>
    struct needs_preprocessing<
        std::vector<hpx::components::server::external_reference, Allocator>>
      : std::false_type
    {
    };
}    // namespace hpx::traits

namespace hpx::components::server {

    // What the ids a checkpoint holds (the ids as they were when it was
    // taken) stand for after restoring it: bind_restored returns the new ids
    // of the restored components, and is given the ids of anything else they
    // refer to (see component_storage::bind_restored). The saved ids are kept
    // without their credits (see naming::detail::get_stripped_gid), so a
    // managed and an unmanaged id of the same component are the same key.
    class restored_ids
    {
    public:
        restored_ids() = default;

        // The id that stands for the saved one now, or an empty id if there
        // is none
        hpx::id_type find(hpx::id_type const& saved) const
        {
            return find(saved.get_gid());
        }
        // The same for a gid, e.g. the one of an external_reference (see
        // component_storage::untranslated)
        hpx::id_type find(naming::gid_type const& saved) const
        {
            auto const it = ids_.find(key_of(saved));
            return it != ids_.end() ? it->second : hpx::invalid_id;
        }

        bool contains(hpx::id_type const& saved) const
        {
            return contains(saved.get_gid());
        }
        bool contains(naming::gid_type const& saved) const
        {
            return ids_.contains(key_of(saved));
        }

        // References to the saved id refer to the given one after
        // bind_restored. It has to be a managed id if the saved references
        // were managed. Returns the id as it is kept here.
        hpx::id_type& add(hpx::id_type const& saved, hpx::id_type now)
        {
            return add(saved.get_gid(), HPX_MOVE(now));
        }
        hpx::id_type& add(naming::gid_type const& saved, hpx::id_type now)
        {
            return ids_.insert_or_assign(key_of(saved), HPX_MOVE(now))
                .first->second;
        }

        // Adds the entries of the given ids whose saved ids aren't here yet,
        // the others are dropped with it
        void merge(restored_ids other)
        {
            ids_.merge(HPX_MOVE(other.ids_));
        }

        void clear() noexcept
        {
            ids_.clear();
        }

        // Drops all ids without releasing them through AGAS. Used after a
        // failed restore has released the components they stand for.
        void abandon() noexcept
        {
            for (auto& entry : ids_)
            {
                entry.second.make_unmanaged();
            }
            ids_.clear();
        }

        [[nodiscard]] std::size_t size() const noexcept
        {
            return ids_.size();
        }
        [[nodiscard]] bool empty() const noexcept
        {
            return ids_.empty();
        }

        // Pairs of a saved id (without credits) and the id it stands for now
        auto begin() const noexcept
        {
            return ids_.begin();
        }
        auto end() const noexcept
        {
            return ids_.end();
        }

    private:
        static naming::gid_type key_of(naming::gid_type const& gid) noexcept
        {
            return naming::detail::get_stripped_gid(gid);
        }

        // Not an aggregate: the keys are kept without credits
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & ids_;
        }

        std::map<naming::gid_type, hpx::id_type> ids_;
    };

    ///////////////////////////////////////////////////////////////////////////
    // A component that was serialized on its locality while it goes on living,
    // see save_living_component.
    struct saved_living_component
    {
        // Whether the type of the component can be saved at all (see
        // traits::component_supports_checkpoint)
        bool supported = false;
        serialization::serialize_buffer<char> data =
            serialization::serialize_buffer<char>();
        std::vector<std::uint64_t> id_positions = {};
    };

    // Serializes the component with the given id and type. Runs on the locality
    // the component lives on. The data it returns owns no credits.
    HPX_MIGRATE_TO_STORAGE_EXPORT saved_living_component save_living_component(
        naming::gid_type const& id, naming::component_type type);

    HPX_DEFINE_PLAIN_ACTION(
        save_living_component, save_living_component_action);
}    // namespace hpx::components::server

#include <hpx/config/warnings_suffix.hpp>

HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::save_living_component_action,
    component_storage_save_living_component_action)
