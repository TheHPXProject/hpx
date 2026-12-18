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
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>

#include <memory>
#include <vector>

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
    //    d) Remove the data from the storage. It is still there if any of the
    //       steps before has failed, e.g. because the target locality can't be
    //       reached.
    //    e) Invoke end_migration, which un-marks the global id and releases all
    //       pending address resolution requests. Those requests now return the
    //       new object location. This is done even if an error has occurred,
    //       otherwise all later requests for this id would wait forever.
    // 2) The action resurrect_component_here_action is executed on the locality
    //    where the object should live. It de-serializes the object and moves it
    //    into a new component instance, which is bound to the object's global
    //    id.
    template <typename Component>
    void resurrect_component_here(std::vector<char> const& data,
        hpx::id_type const& to_resurrect, hpx::id_type const& storage)
    {
        // The managed ids in the data get the credits the data owns, as soon
        // as they are de-serialized. If the re-creation fails, also in the
        // middle of the de-serialization, they give them back. So the storage
        // takes the same credits once more, right before: it owns them,
        // whatever happens to the ids of this try, and gives them back when it
        // removes the data after a successful re-creation. A try that fails
        // before it gets here renews nothing.
        hpx::async<component_storage::renew_credits_action>(
            storage, naming::detail::get_stripped_gid(to_resurrect.get_gid()))
            .get();

        std::shared_ptr<Component> ptr;
        {
            serialization::input_archive archive(data, data.size(), nullptr);
            archive >> ptr;
        }

        // This moves the state out of the object. What is left of it was never
        // bound to a global id, so it can simply be destroyed.
        //
        // The id is passed on unmanaged: this operation doesn't change who
        // refers to the object. With a managed id, it would hand over the
        // reference of its argument to its result. On the same locality that is
        // the one of the original caller.
        using components::stubs::runtime_support;
        runtime_support::migrate_component_async<Component>(hpx::find_here(),
            ptr,
            hpx::id_type(to_resurrect.get_gid(),
                hpx::id_type::management_type::unmanaged))
            .get();
    }

    template <typename Component>
    struct resurrect_component_here_action
      : ::hpx::actions::action<void (*)(std::vector<char> const&,
                                   hpx::id_type const&, hpx::id_type const&),
            &resurrect_component_here<Component>,
            resurrect_component_here_action<Component>>
    {
    };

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

        if (naming::get_locality_id_from_id(to_resurrect) != get_locality_id())
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "hpx::components::server::trigger_migrate_from_storage_here",
                "this function has to be executed on the locality responsible "
                "for managing the address of the given object");
        }

        auto const [storage, addr] = agas::begin_migration(to_resurrect).get();
        auto const end_migration = hpx::experimental::scope_exit(
            [&]() { agas::end_migration(to_resurrect); });

        // a living object is bound to a locality, a stored one to its storage
        if (naming::is_locality(storage))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "hpx::components::server::trigger_migrate_from_storage_here",
                "the given object is not stored in a component_storage");
        }

        naming::gid_type const gid =
            naming::detail::get_stripped_gid(to_resurrect.get_gid());

        // if the target locality is not specified, use the last locality where
        // the object was living before
        hpx::id_type const target = target_locality ?
            target_locality :
            hpx::id_type(
                addr.locality_, hpx::id_type::management_type::unmanaged);

        std::vector<char> const data =
            hpx::async<component_storage::get_data_action>(storage, gid).get();

        hpx::async<resurrect_component_here_action<Component>>(
            target, data, to_resurrect, storage)
            .get();

        // remove the data, the re-created object has its own credits now
        hpx::async<component_storage::migrate_from_here_action>(storage, gid)
            .get();
        return to_resurrect;
    }

    template <typename Component>
    struct trigger_migrate_from_storage_here_action
      : ::hpx::actions::action<hpx::id_type (*)(
                                   hpx::id_type const&, hpx::id_type const&),
            &trigger_migrate_from_storage_here<Component>,
            trigger_migrate_from_storage_here_action<Component>>
    {
    };
}    // namespace hpx::components::server
