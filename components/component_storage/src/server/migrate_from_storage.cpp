//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>
#include <hpx/components/component_storage/server/migrate_from_storage.hpp>

#include <algorithm>
#include <vector>

namespace hpx::components::server {

    namespace detail {

        namespace {

            // Gives back those of the credits a re-creation has renewed that no
            // managed id it has loaded owns: the de-serialization failed before
            // it got to them (or skipped them). The others are given back by
            // the loaded ids themselves.
            //
            // Each loaded id is matched to one renewed credit of the same gid,
            // of the same amount if there is one (they are the same normally,
            // the data was written with the stored credits). A credit matched
            // wrongly is kept, which only keeps the object it refers to alive
            // too long. A credit given back although a loaded id owns it could
            // delete an object that is still used, so nothing is given back if
            // this fails.
            void return_not_loaded_credits(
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
                                naming::detail::get_stripped_gid(*it) !=
                                    stripped)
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

                    left.erase(std::remove(left.begin(), left.end(),
                                   naming::invalid_gid),
                        left.end());
                    component_storage::return_credits(left);
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
                catch (...)
                {
                    // the credits are kept, the objects they refer to stay
                    // alive
                }
            }
        }    // namespace

        naming::address resurrect_here(component_data const& data,
            hpx::id_type const& to_resurrect, hpx::id_type const& storage,
            component_loader_type const load)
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
            auto const give_back = hpx::experimental::scope_exit(
                [&]() { return_not_loaded_credits(renewed.gids, loaded); });

            // The loader moves the de-serialized state into a new instance
            // that gets the object's global id (see create_migrated_here).
            // What is left of the de-serialized object was never bound to a
            // global id, so it is simply destroyed.
            return load(archive, to_resurrect.get_gid());
        }

        hpx::id_type trigger_migrate_from_storage_here(
            hpx::id_type const& to_resurrect,
            hpx::id_type const& target_locality, resurrect_function resurrect)
        {
            if (naming::get_locality_id_from_id(to_resurrect) !=
                get_locality_id())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "hpx::components::server::trigger_migrate_from_storage_"
                    "here",
                    "this function has to be executed on the locality "
                    "responsible "
                    "for managing the address of the given object");
            }

            auto const [storage, addr, attempt] =
                agas::detail::begin_migration(to_resurrect, true).get();

            // End the migration if an error occurs before it is committed
            bool committed = false;
            auto const end_migration = hpx::experimental::scope_exit([&]() {
                if (!committed)
                {
                    agas::detail::end_migration(to_resurrect, attempt);
                }
            });

            // a living object is bound to a locality, a stored one to its
            // storage
            if (naming::is_locality(storage))
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "hpx::components::server::trigger_migrate_from_storage_"
                    "here",
                    "the given object is not stored in a component_storage");
            }

            naming::gid_type const gid =
                naming::detail::get_stripped_gid(to_resurrect.get_gid());

            // if the target locality is not specified, use the last locality
            // where the object was living before
            hpx::id_type const target = target_locality ?
                target_locality :
                hpx::id_type(
                    addr.locality_, hpx::id_type::management_type::unmanaged);

            stored_data const stored =
                hpx::async<component_storage::get_data_action>(storage, gid)
                    .get();

            naming::address const new_addr = resurrect(target, stored, storage);

            // Tests may lose the target locality at this point (see
            // hpx::components::testing::set_migration_commit_hook).
            detail::call_migration_commit_hook(to_resurrect);

            // Commit: bind the id to the new instance and end the migration.
            // AGAS refuses if the target locality is known to be lost. The
            // migration is still in progress then, it is ended by the scope
            // guard above, and the data stays in the storage: the id is still
            // bound to it.
            if (!agas::detail::end_migration_with_address(
                    to_resurrect, new_addr, attempt))
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "hpx::components::server::trigger_migrate_from_storage_"
                    "here",
                    "could not bind the re-created object to its global id");
            }
            committed = true;

            // Remove the data, the re-created object has its own credits now.
            // The object lives on the target locality already, a failure here
            // must not be reported as a failed re-creation: the data is left
            // over in the storage then (see step 1e in
            // migrate_from_storage.hpp).
            try
            {
                hpx::async<component_storage::remove_data_action>(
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
    }    // namespace detail

    naming::address resurrect_any_component_here(component_data const& data,
        hpx::id_type const& to_resurrect, hpx::id_type const& storage,
        naming::component_type const type)
    {
        // Fail before anything is renewed: the data stays in the storage, the
        // object can be re-created once the module of its type is loaded.
        component_loader_type const load = components::loader(type);
        if (load == nullptr)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::components::server::resurrect_any_component_here",
                "the stored object {} has the type {}, which can't be "
                "re-created on this locality: its module isn't loaded, or it "
                "doesn't support checkpoints (see "
                "traits::component_supports_checkpoint)",
                to_resurrect, components::get_component_type_name(type));
        }
        return detail::resurrect_here(data, to_resurrect, storage, load);
    }

    hpx::id_type trigger_migrate_any_from_storage_here(
        hpx::id_type const& to_resurrect, hpx::id_type const& target_locality)
    {
        return detail::trigger_migrate_from_storage_here(to_resurrect,
            target_locality,
            [&](hpx::id_type const& target, stored_data const& stored,
                hpx::id_type const& storage) {
                return hpx::async<resurrect_any_component_here_action>(
                    target, stored.data, to_resurrect, storage, stored.type)
                    .get();
            });
    }
}    // namespace hpx::components::server
