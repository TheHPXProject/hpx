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

#include <algorithm>
#include <memory>
#include <vector>

namespace hpx::components::server {

    namespace detail {

        // Gives back those of the credits a re-creation has renewed that no
        // managed id it has loaded owns: the de-serialization failed before it
        // got to them (or skipped them). The others are given back by the
        // loaded ids themselves.
        //
        // Each loaded id is matched to one renewed credit of the same gid, of
        // the same amount if there is one (they are the same normally, the
        // data was written with the stored credits). A credit matched wrongly
        // is kept, which only keeps the object it refers to alive too long. A
        // credit given back although a loaded id owns it could delete an
        // object that is still used, so nothing is given back if this fails.
        inline void return_not_loaded_credits(
            std::vector<naming::gid_type> const& renewed,
            std::vector<naming::gid_type> const& loaded) noexcept
        {
            try
            {
                std::vector<naming::gid_type> left(renewed);
                for (naming::gid_type const& gid : loaded)
                {
                    naming::gid_type const stripped =
                        naming::detail::get_stripped_gid(gid);
                    auto match = left.end();
                    for (auto it = left.begin(); it != left.end(); ++it)
                    {
                        if (*it == naming::invalid_gid ||
                            naming::detail::get_stripped_gid(*it) != stripped)
                        {
                            continue;
                        }
                        if (naming::detail::get_credit_from_gid(*it) ==
                            naming::detail::get_credit_from_gid(gid))
                        {
                            match = it;
                            break;
                        }
                        if (match == left.end())
                        {
                            match = it;
                        }
                    }
                    if (match != left.end())
                    {
                        *match = naming::invalid_gid;
                    }
                }

                left.erase(
                    std::remove(left.begin(), left.end(), naming::invalid_gid),
                    left.end());
                component_storage::return_credits(left);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (...)
            {
                // the credits are kept, the objects they refer to stay alive
            }
        }
    }    // namespace detail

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
    //       runtime_support::migrate_component_to_here).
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
    template <typename Component>
    naming::address resurrect_component_here(std::vector<char> const& data,
        hpx::id_type const& to_resurrect, hpx::id_type const& storage)
    {
        std::shared_ptr<Component> ptr;
        {
            serialization::input_archive archive(data, data.size(), nullptr);

            // the de-serialization records the managed ids it loads here
            auto const& loaded =
                archive
                    .get_extra_data<serialization::detail::loaded_gid_types>()
                    .gids();

            // The managed ids in the data get the credits the data owns, as
            // soon as they are de-serialized. If the re-creation fails, also
            // in the middle of the de-serialization, they give them back. So
            // the storage takes the same credits once more, right before: it
            // owns them, whatever happens to the ids of this try, and gives
            // them back when it removes the data after a successful
            // re-creation. A try that fails before it gets here renews
            // nothing.
            renewed_credits const renewed =
                hpx::async<component_storage::renew_credits_action>(storage,
                    naming::detail::get_stripped_gid(to_resurrect.get_gid()))
                    .get();

            // Whether it succeeds or fails, the renewed credits of the ids the
            // de-serialization hasn't loaded are owned by nobody: give them
            // back. The loaded ids give back their own if they go away.
            auto const give_back = hpx::experimental::scope_exit([&]() {
                detail::return_not_loaded_credits(renewed.gids, loaded);
            });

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
        return runtime_support::migrate_component_async<Component>(
            hpx::find_here(), ptr,
            hpx::id_type(to_resurrect.get_gid(),
                hpx::id_type::management_type::unmanaged))
            .get();
    }

    template <typename Component>
    struct resurrect_component_here_action
      : ::hpx::actions::action<naming::address (*)(std::vector<char> const&,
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

        // End the migration if an error occurs before it is committed
        bool committed = false;
        auto const end_migration = hpx::experimental::scope_exit([&]() {
            if (!committed)
            {
                agas::end_migration(to_resurrect);
            }
        });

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

        stored_data const stored =
            hpx::async<component_storage::get_data_action>(storage, gid).get();
        std::vector<char> const& data = stored.data;

        naming::address const new_addr =
            hpx::async<resurrect_component_here_action<Component>>(
                target, data, to_resurrect, storage)
                .get();

        // Tests may lose the target locality at this point (see
        // hpx::components::testing::set_migration_commit_hook).
        detail::call_migration_commit_hook(to_resurrect);

        // Commit: bind the id to the new instance and end the migration. AGAS
        // refuses if the target locality is known to be lost. The migration
        // is still in progress then, it is ended by the scope guard above, and
        // the data stays in the storage: the id is still bound to it.
        if (!agas::end_migration(to_resurrect, new_addr))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "hpx::components::server::trigger_migrate_from_storage_here",
                "could not bind the re-created object to its global id");
        }
        committed = true;

        // Remove the data, the re-created object has its own credits now. The
        // object lives on the target locality already, a failure here must
        // not be reported as a failed re-creation: the data is left over in
        // the storage then (see step 1e above).
        try
        {
            hpx::async<component_storage::migrate_from_here_action>(
                storage, gid, stored.generation)
                .get();
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
        catch (...)
        {
            // the storage keeps the data until it is replaced or deleted
        }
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
