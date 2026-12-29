//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>

namespace hpx::components::server {

    ///////////////////////////////////////////////////////////////////////////
    // Migrate given component from the storage it is stored in
    //
    // There is no living object that could be migrated, so this can't use the
    // normal migration. It is performed in several steps:
    //
    // 1) The action trigger_migrate_from_storage_here_action is invoked on the
    //    locality which is responsible for managing the address resolution for
    //    the object which has to be re-created. It performs these steps:
    //    a) Invoke agas::begin_migration, which marks the global id in AGAS,
    //       deferring all address resolution requests until end_migration is
    //       called. This also returns the storage the object is stored in.
    //    b) Retrieve a copy of the object's data from the storage.
    //    c) Re-create the object (see step 2).
    //    d) Commit the re-creation: rebind the global id to the new instance
    //       and end the migration (agas::end_migration with the new address),
    //       atomically. This releases all pending address resolution
    //       requests, which now return the new object location. If an error
    //       has occurred, or if AGAS refuses the commit (e.g. because the
    //       target locality was lost meanwhile), the migration is ended
    //       without rebinding the id, otherwise all later requests for this
    //       id would wait forever. The id is still bound to the storage then,
    //       the data is still stored there, so the object can be re-created
    //       again later, and a new instance that was created already is
    //       destroyed on its locality (see
    //       components::server::create_migrated_here).
    //    e) Remove the data from the storage, only once the commit has
    //       succeeded. If this fails, the data is left over in the storage. A
    //       later migration of the object to the same storage replaces it,
    //       and the storage gives back its credits (see
    //       component_storage::store). Only the entry the object was
    //       re-created from is removed (see the generation returned by
    //       component_storage::get_data): the object is in use once its id is
    //       rebound, and may have been migrated to the same storage again
    //       already.
    // 2) The action resurrect_component_here_action is executed on the locality
    //    where the object should live. It de-serializes the object and moves it
    //    into a new component instance, which gets the object's global id. The
    //    id is bound to it by step 1d only. It returns the new instance's
    //    address.
    //
    // The component's type is either given by the caller, or it is the one the
    // storage has recorded for the data (trigger_migrate_any_from_storage_here
    // and resurrect_any_component_here). The re-creation uses the loader
    // registered for that type then (see components::loader), which needs the
    // module of the type to be loaded on the target locality.
    //
    // Only steps 1c and 2 depend on the type: the other steps are done by the
    // functions in namespace detail below, for all types alike.
    namespace detail {

        // Step 2 for the loader of the component's type: the loader
        // de-serializes the object from the archive and creates the new
        // instance.
        HPX_MIGRATE_TO_STORAGE_EXPORT naming::address resurrect_here(
            component_data const& data, hpx::id_type const& to_resurrect,
            hpx::id_type const& storage, component_loader_type load);

        // Step 1c: re-create the object from the given data on the given
        // target locality, returns the new instance's address.
        using resurrect_function =
            hpx::function_ref<naming::address(hpx::id_type const& target,
                stored_data const& stored, hpx::id_type const& storage)>;

        // Step 1, the re-creation itself is done by the given function.
        HPX_MIGRATE_TO_STORAGE_EXPORT hpx::id_type
        trigger_migrate_from_storage_here(hpx::id_type const& to_resurrect,
            hpx::id_type const& target_locality, resurrect_function resurrect);
    }    // namespace detail

    // Step 2 for an object of the given type.
    template <typename Component>
    naming::address resurrect_component_here(component_data const& data,
        hpx::id_type const& to_resurrect, hpx::id_type const& storage)
    {
        return detail::resurrect_here(
            data, to_resurrect, storage, &load_component<Component>);
    }

    template <typename Component>
    struct resurrect_component_here_action
      : ::hpx::actions::action<naming::address (*)(component_data const&,
                                   hpx::id_type const&, hpx::id_type const&),
            &resurrect_component_here<Component>,
            resurrect_component_here_action<Component>>
    {
    };

    // Step 2 for an object of the type the storage has recorded for it. Fails
    // if no loader is registered for that type on this locality.
    HPX_MIGRATE_TO_STORAGE_EXPORT naming::address resurrect_any_component_here(
        component_data const& data, hpx::id_type const& to_resurrect,
        hpx::id_type const& storage, naming::component_type type);

    HPX_DEFINE_PLAIN_ACTION(
        resurrect_any_component_here, resurrect_any_component_here_action);

    ///////////////////////////////////////////////////////////////////////////
    // This is executed on the locality responsible for managing the address
    // resolution for the given object.
    template <typename Component>
    hpx::id_type trigger_migrate_from_storage_here(
        hpx::id_type const& to_resurrect, hpx::id_type const& target_locality)
    {
        if constexpr (!traits::component_supports_migration<Component>::call())
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "hpx::components::server::trigger_migrate_from_storage_here",
                "attempting to migrate an instance of a component which "
                "does not support migration");
        }
        else
        {
            return detail::trigger_migrate_from_storage_here(to_resurrect,
                target_locality,
                [&](hpx::id_type const& target, stored_data const& stored,
                    hpx::id_type const& storage) {
                    return hpx::async<
                        resurrect_component_here_action<Component>>(
                        target, stored.data, to_resurrect, storage)
                        .get();
                });
        }
    }

    template <typename Component>
    struct trigger_migrate_from_storage_here_action
      : ::hpx::actions::action<hpx::id_type (*)(
                                   hpx::id_type const&, hpx::id_type const&),
            &trigger_migrate_from_storage_here<Component>,
            trigger_migrate_from_storage_here_action<Component>>
    {
    };

    // The same for an object of the type the storage has recorded for it.
    HPX_MIGRATE_TO_STORAGE_EXPORT hpx::id_type
    trigger_migrate_any_from_storage_here(
        hpx::id_type const& to_resurrect, hpx::id_type const& target_locality);

    HPX_DEFINE_PLAIN_ACTION(trigger_migrate_any_from_storage_here,
        trigger_migrate_any_from_storage_here_action);
}    // namespace hpx::components::server

HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::resurrect_any_component_here_action,
    component_storage_resurrect_any_component_here_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::server::trigger_migrate_any_from_storage_here_action,
    component_storage_trigger_migrate_any_from_storage_here_action)
