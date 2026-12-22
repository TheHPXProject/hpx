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

#include <cstdint>
#include <map>
#include <string>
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
        // console of the restoring application.
        bool is_console = false;
    };

    struct storage_checkpoint
    {
        // Has to change with every change of the format
        static constexpr std::uint32_t current_version = 1;

        std::uint32_t version = current_version;
        std::vector<saved_component> components;
        std::vector<external_reference> external;
    };

    // Maps the ids a checkpoint holds (the ids as they were when it was taken,
    // without credits, see naming::detail::get_stripped_gid) to the ids they
    // stand for after restoring it. See component_storage::bind_restored.
    using restored_ids = std::map<naming::gid_type, hpx::id_type>;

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
