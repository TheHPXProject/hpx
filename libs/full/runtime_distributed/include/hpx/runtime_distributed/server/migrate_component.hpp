//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/runtime_distributed/find_here.hpp>

#include <hpx/runtime_distributed/stubs/runtime_support.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::components::server {

    // The result of step 3 of the migration (see below): the id to report to
    // the caller of migrate and the address of the new instance of the
    // object (invalid if the binding of the object's id is to be left as it
    // is).
    HPX_CXX_EXPORT using migrate_component_result =
        std::pair<hpx::id_type, naming::address>;

    ///////////////////////////////////////////////////////////////////////////
    //
    // Migrate a given component instance to the specified target locality (the
    // component instance is called 'object' below).
    //
    // Migration of an object will involve at least two localities, but can
    // touch on up to 4 localities:
    //
    // A) The locality on which the migration operation is triggered. This is
    //    the locality where `hpx::components::migrate()` is invoked.
    // B) The locality where the object to be migrated is currently located.
    // C) The locality where the object should be moved (migrated) to.
    // D) The locality which hosts the AGAS instance responsible for resolving
    //    the global address of the object to be migrated.
    //
    //    The localities B and C will be different, while the localities A and
    //    D could be the same as either of the others.
    //
    // Object migration is performed in several steps:
    //
    // 1) The migration is triggered on locality A by invoking the `migrate()`
    //    function. This invokes the action `perform_migrate_component_action`
    //    on the locality where the object to migrate is currently located
    //    (locality B).
    //
    //    The action `perform_migrate_component_action` executes the following
    //    steps:
    //    a) Invoke `agas::begin_migration` on locality D, which marks the
    //       global id in AGAS, deferring all address resolution requests
    //       until the migration has ended (see step 2b).
    //    b) It marks the object that is about to be migrated as 'was
    //       migrated'. This information is stored in the AGAS client side
    //       representation on locality B. It is used to forward all incoming
    //       parcels to the locality managing the object's address (D), where
    //       they are held back until the migration has ended. It is also used
    //       to force any locally triggered actions for the object to go
    //       through the parcel layer. For this, the object to be migrated is
    //       removed from the local AGAS cache.
    //    c) It will delay the next step until no more actions (threads) are
    //       pending or currently running for the object to be migrated (the
    //       object is unpinned).
    //    d) It will trigger the actual migration operation (see step 2).
    //
    //    In order to keep track of any pending and currently running actions
    //    (threads) for the object to migrate, any thread that is being
    //    scheduled will pin the object. The object will be unpinned only once
    //    the scheduled thread has executed to completion. Any last unpinning
    //    of the object will release any possibly pending migration operations
    //    (see step 1c).
    //
    // 2) The migration is triggered by invoking the action
    //    `trigger_migration_component_action` on the locality that is
    //    responsible for managing the address resolution for the object that
    //    has to be migrated (locality D).
    //
    //    The action `trigger_migration_component_action` performs 2 steps:
    //    a) Invoke the actual migration operation (see step 3), which returns
    //       the address of the new instance of the object (on locality C).
    //    b) If that succeeded, commit the migration: invoke
    //       `agas::end_migration` with the new address, which rebinds the
    //       global id to the new instance and ends the migration, atomically.
    //       This releases all pending address resolution requests, which now
    //       return the new object location (on locality C). If step 3 failed,
    //       invoke `agas::end_migration` without rebinding the id: the pending
    //       requests return the old location (on locality B).
    //
    // 3) The actual migration (`migrate_component_action`) is executed on the
    //    locality where the object is currently located (locality B). This
    //    involves several steps as well:
    //    a) Retrieve the (shared-) pointer to the object. The object is
    //       deleted by the deleter associated with the shared pointer if it
    //       was marked as migrated.
    //    b) Invoke the action `runtime_support::migrate_component_here` on the
    //       locality where the object has to be moved to. This passes along
    //       the shared pointer to the object and recreates the object on the
    //       target locality. The new instance gets the object's global id,
    //       but the id is not rebound to it in AGAS (see step 2b). The action
    //       returns the address of the new instance.
    //    c) If that succeeded, mark the old object (through the original
    //       shared pointer) as migrated which will delete it once the shared
    //       pointer goes out of scope. Otherwise (the target locality has
    //       refused the object, it has failed to create the new instance, or
    //       it was lost), un-mark the old object: it stays where it is and
    //       is used again once the migration has ended.
    //
    //    The entry in the AGAS client side representation on locality B which
    //    marks the object as 'was migrated' will be left untouched (for now).
    //    This is necessary to allow for all parcels which where still resolved
    //    to the old locality will be properly forwarded to the new location
    //    of the object. Eventually this entry will have to be cleaned up no
    //    later than when the object is destroyed.
    //
    // Losing a locality during a migration:
    //
    // - Locality C is lost before it has answered step 3b: step 3b fails (with
    //   locality_was_disconnected once C has been disconnected), the object
    //   stays on locality B, and its id remains bound to it.
    // - Locality B is lost before step 3 (e.g. while it waits for the object
    //   to be unpinned, step 1c): nobody would end the migration anymore.
    //   Locality D records which locality has started a migration (B) and
    //   ends it once B is dropped (by hpx::force_disconnect, see
    //   agas::end_migrations_of_locality). The pending requests return the
    //   old location then, and the calls to it fail with
    //   locality_was_disconnected. The object is lost with locality B.
    // - Locality B is lost during step 3: the migration is not committed. A
    //   new instance which was created on locality C already is destroyed
    //   there, it waits for the end of the migration and finds the id still
    //   bound to the old instance (see runtime_support::
    //   migrate_component_to_here). The object is lost with locality B.
    // - A locality lost after the commit (step 2b) loses the object only if
    //   it is the object's new locality (C), as any other object living
    //   there.
    //
    // Note that the commit happens after locality B has deleted the old
    // instance: if locality C is lost after it has answered step 3b but
    // before locality D has committed the migration, the object is lost.
    //
    ///////////////////////////////////////////////////////////////////////////
    // This is step 3 of the migration process
    //
    // This will be executed on the locality where the object lives which is
    // to be migrated
    namespace detail {

        // trigger the actual migration, returns the id of the migrated
        // object and the address of the new instance (see migrate_component
        // below)
        template <typename Component, typename DistPolicy>
        future<migrate_component_result> migrate_component_postproc(
            std::shared_ptr<Component> const& ptr, id_type const& to_migrate,
            DistPolicy const& policy)
        {
            using components::stubs::runtime_support;

            std::uint32_t const pin_count = ptr->pin_count();

            if (pin_count == ~0x0u)
            {
                ptr->unmark_as_migrated(to_migrate);

                return hpx::make_exceptional_future<migrate_component_result>(
                    HPX_GET_EXCEPTION(hpx::error::invalid_status,
                        "hpx::components::server::migrate_component",
                        "attempting to migrate an instance of a component "
                        "that was already migrated"));
            }

            if (pin_count != 0)
            {
                ptr->unmark_as_migrated(to_migrate);

                return hpx::make_exceptional_future<migrate_component_result>(
                    HPX_GET_EXCEPTION(hpx::error::migration_needs_retry,
                        "hpx::components::server::migrate_component",
                        "attempting to migrate an instance of a component "
                        "that is currently pinned"));
            }

            // This is invoked once the target locality has answered
            auto on_answer = [ptr, to_migrate](
                                 auto&& f) -> migrate_component_result {
                if (f.has_exception())
                {
                    // The target locality refused or failed to create the
                    // new instance, or it was lost. The object stays here:
                    // it must not be marked as migrated, as that would make
                    // the shared pointer's deleter destroy it (and
                    // unmark_as_migrated expects it unpinned). Make it
                    // resident again instead, local actions and incoming
                    // parcels are executed here from now on. The parcels
                    // held back by AGAS during the migration are released by
                    // end_migration once this error has reached the locality
                    // managing the object's address.
                    ptr->unmark_as_migrated(to_migrate);
                    f.get();    // rethrow the error
                }

                // The new instance exists on the target locality, this one is
                // deleted once the last shared pointer to it goes out of
                // scope.
                ptr->mark_as_migrated();

                // The target locality returns the address of the new
                // instance, the locality managing the id binds the id to it.
                // A policy may implement this step differently: the component
                // storage binds the id to itself and returns the id to report
                // to the caller (see component_storage_policy), nothing is to
                // be bound then.
                if constexpr (std::is_same_v<std::decay_t<decltype(f.get())>,
                                  naming::address>)
                {
                    return migrate_component_result(to_migrate, f.get());
                }
                else
                {
                    return migrate_component_result(f.get(), naming::address());
                }
            };

            return runtime_support::migrate_component_async<Component>(
                policy, ptr, to_migrate)
                .then(launch::sync, HPX_MOVE(on_answer));
        }
    }    // namespace detail

    // Returns the id to report to the caller of migrate together with the
    // address of the new instance of the object, or an invalid address if
    // the binding of the object's id is to be left as it is.
    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    future<migrate_component_result> migrate_component(
        id_type const& to_migrate, naming::address const& addr,
        DistPolicy const& policy)
    {
        // retrieve pointer to object (must be local)
        // NOTE: this does not pin the object
        std::shared_ptr<Component> ptr =
            hpx::detail::get_ptr_for_migration<Component>(addr, to_migrate);

        // 'migration' to same locality as before is a no-op
        if (policy.get_next_target() == hpx::find_here())
        {
            ptr->unmark_as_migrated(to_migrate);
            return make_ready_future(
                migrate_component_result(to_migrate, naming::address()));
        }

        if constexpr (!traits::component_supports_migration<Component>::call())
        {
            ptr->unmark_as_migrated(to_migrate);
            return hpx::make_exceptional_future<migrate_component_result>(
                HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    "hpx::components::server::migrate_component",
                    "attempting to migrate an instance of a component that "
                    "does not support migration"));
        }

        // perform actual migration by sending data over to target locality
        return detail::migrate_component_postproc<Component>(
            ptr, to_migrate, policy);
    }

    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    struct migrate_component_action
      : ::hpx::actions::action<future<migrate_component_result> (*)(
                                   id_type const&, naming::address const&,
                                   DistPolicy const&),
            &migrate_component<Component, DistPolicy>,
            migrate_component_action<Component, DistPolicy>>
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // This is step 2 of the migration process
    //
    // This is executed on the locality responsible for managing the address
    // resolution for the given object.
    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    future<id_type> trigger_migrate_component(id_type const& to_migrate,
        DistPolicy const& policy, hpx::id_type const& id,
        naming::address const& addr)
    {
        if constexpr (!traits::component_supports_migration<Component>::call())
        {
            return hpx::make_exceptional_future<id_type>(
                HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    "hpx::components::server::trigger_migrate_component",
                    "attempting to migrate an instance of a component that "
                    "does not support migration"));
        }

        if (naming::get_locality_id_from_id(to_migrate) != get_locality_id())
        {
            return hpx::make_exceptional_future<id_type>(HPX_GET_EXCEPTION(
                hpx::error::invalid_status,
                "hpx::components::server::trigger_migrate_component",
                "this function has to be executed on the locality "
                "responsible for managing the address of the given object"));
        }

        // perform actual object migration
        using action_type = migrate_component_action<Component, DistPolicy>;

        // force unwrapping of the outer future
        future<migrate_component_result> f =
            async(action_type(), id, to_migrate, addr, policy);

        return f.then(launch::sync,
            [=](future<migrate_component_result>&& fut) -> future<id_type> {
                if (!fut.has_exception())
                {
                    // Commit the migration: rebind the id to the new
                    // instance and end the migration, atomically. Until here
                    // the id was bound to the old instance, which was kept
                    // usable until the new one was created. This fails if the
                    // migration was ended meanwhile, because the locality it
                    // was started from was lost (see
                    // agas::end_migrations_of_locality). The new instance is
                    // destroyed then (see discard_uncommitted_migration).
                    auto const [result, new_addr] = fut.get();
                    if (new_addr && !agas::end_migration(to_migrate, new_addr))
                    {
                        return hpx::make_exceptional_future<id_type>(
                            HPX_GET_EXCEPTION(
                                hpx::error::locality_was_disconnected,
                                "hpx::components::server::"
                                "trigger_migrate_component",
                                "the migration was abandoned, the locality "
                                "the object was migrated from was lost"));
                    }

                    // The address is invalid if the binding is to be left as
                    // it is (see migrate_component above).
                    if (!new_addr)
                    {
                        agas::end_migration(to_migrate);
                    }
                    return hpx::make_ready_future(result);
                }

                // The migration failed, the id is still bound to the old
                // instance.
                agas::end_migration(to_migrate);
                try
                {
                    fut.get();    // rethrow exception
                }
                catch (hpx::exception const& e)
                {
                    // simply retry if the migration operation detected
                    // a (global) race between scheduled actions waiting
                    // in AGAS and other migration operations
                    if (e.get_error() == hpx::error::migration_needs_retry)
                    {
                        return trigger_migrate_component<Component>(
                            to_migrate, policy, id, addr);
                    }
                    throw;
                }
                return hpx::make_ready_future(to_migrate);    // not reached
            });
    }

    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    struct trigger_migrate_component_action
      : ::hpx::actions::action<future<id_type> (*)(id_type const&,
                                   DistPolicy const&, hpx::id_type const&,
                                   naming::address const&),
            &trigger_migrate_component<Component, DistPolicy>,
            trigger_migrate_component_action<Component, DistPolicy>>
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // This is step 1 of the migration process
    //
    // This is executed on the locality where the object to migrate is
    // currently located.
    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    future<id_type> perform_migrate_component(
        id_type const& to_migrate, DistPolicy const& policy)
    {
        if constexpr (!traits::component_supports_migration<Component>::call())
        {
            return hpx::make_exceptional_future<id_type>(
                HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    "hpx::components::server::perform_migrate_component",
                    "attempting to migrate an instance of a component that "
                    "does not support migration"));
        }

        auto start_migration_op =
            [=](future<std::shared_ptr<Component>>&& f) -> future<id_type> {
            std::shared_ptr<Component> ptr = f.get();

            using bm_result = std::pair<hpx::id_type, naming::address>;

            auto begin_migration_op =
                [ptr = HPX_MOVE(ptr), to_migrate, policy](
                    hpx::future<bm_result>&& bmf) mutable -> future<id_type> {
                auto r = bmf.get();    // propagate exceptions

                // Delay the start of the migration operation until no more
                // actions (threads) are pending or currently running for the
                // given object (until the object is unpinned).
                future<void> trigger_migration =
                    ptr->mark_as_migrated(to_migrate);

                // Unpin the object, will trigger migration if this is the only
                // pin-count.
                ptr.reset();

                // Once the migration is possible (object is not pinned anymore
                // trigger the necessary actions)
                auto migration_op = [=](future<void>&& f) -> future<id_type> {
                    // end migration operation in case of error
                    if (f.has_exception())
                    {
                        agas::end_migration(to_migrate);
                    }

                    f.get();    // rethrow exception

                    // now trigger 2nd step of migration
                    using action_type =
                        trigger_migrate_component_action<Component, DistPolicy>;

                    return async(action_type(),
                        naming::get_locality_from_id(to_migrate), to_migrate,
                        policy, r.first, r.second);
                };

                // run on separate thread
                return trigger_migration.then(
                    launch::async, HPX_MOVE(migration_op));
            };

            // mark object in AGAS as being migrated first
            return agas::begin_migration(to_migrate)
                .then(launch::sync, HPX_MOVE(begin_migration_op));
        };

        // retrieve pointer to object (must be local)
        return hpx::get_ptr<Component>(to_migrate)
            .then(launch::sync, HPX_MOVE(start_migration_op));
    }

    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    struct perform_migrate_component_action
      : ::hpx::actions::action<future<id_type> (*)(
                                   id_type const&, DistPolicy const&),
            &perform_migrate_component<Component, DistPolicy>,
            perform_migrate_component_action<Component, DistPolicy>>
    {
    };
}    // namespace hpx::components::server
