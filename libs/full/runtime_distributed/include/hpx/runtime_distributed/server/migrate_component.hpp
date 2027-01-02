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
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/runtime_distributed/find_here.hpp>

#include <hpx/runtime_distributed/stubs/runtime_support.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <exception>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::components::testing {

    /// Install a function that is called on the locality an object is migrated
    /// from, after the target locality has created the new instance and before
    /// the migration is committed. An object re-created from a component
    /// storage is committed by the locality managing its id, the function is
    /// called there. For testing only: it allows to lose a locality at that
    /// point. An empty function removes it.
    HPX_CXX_EXPORT HPX_EXPORT void set_migration_commit_hook(
        hpx::function<void(hpx::id_type const&)> hook);
}    // namespace hpx::components::testing

namespace hpx::components::server {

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
    //    a) Invoke the actual migration operation (see step 3), which commits
    //       and ends the migration if it succeeds.
    //    b) If step 3 failed, invoke `agas::end_migration` without rebinding
    //       the id: the pending address resolution requests return the old
    //       location (on locality B).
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
    //       but the id is not rebound to it in AGAS (see step 3c). The action
    //       returns the address of the new instance.
    //    c) If that succeeded, commit the migration: invoke
    //       `agas::end_migration` with the new address, which rebinds the
    //       global id to the new instance and ends the migration on locality
    //       D, atomically. This releases all pending address resolution
    //       requests, which now return the new object location (on locality
    //       C). The commit fails if locality C is known to be lost.
    //    d) If the commit succeeded, mark the old object (through the original
    //       shared pointer) as migrated which will delete it once the shared
    //       pointer goes out of scope. Otherwise (the target locality has
    //       refused the object, it has failed to create the new instance, it
    //       was lost, or the commit failed), un-mark the old object: it stays
    //       where it is and is used again once the migration has ended (see
    //       step 2b).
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
    // - Locality C is lost before the commit (step 3c): step 3b fails (with
    //   locality_was_disconnected once C has been disconnected), or the
    //   commit fails, the object stays on locality B, and its id remains
    //   bound to it.
    // - Locality B is lost before step 3 (e.g. while it waits for the object
    //   to be unpinned, step 1c): nobody would end the migration anymore.
    //   Locality D records which locality has started a migration (B) and
    //   ends it once it has noticed the loss of B (by hpx::force_disconnect
    //   or failure detection, see parcelset::detail::locality_lost). The
    //   pending requests return the old location then, and the calls to it
    //   fail with locality_was_disconnected. The object is lost with
    //   locality B.
    // - Locality B is lost during step 3, before the commit: the migration is
    //   not committed. A new instance which was created on locality C already
    //   is destroyed there, it waits for the end of the migration and finds
    //   the id still bound to the old instance (see runtime_support::
    //   migrate_component_to_here). The object is lost with locality B.
    // - A locality lost after the commit loses the object only if it is the
    //   object's new locality (C), as any other object living there.
    //
    ///////////////////////////////////////////////////////////////////////////
    // This is step 3 of the migration process
    //
    // This will be executed on the locality where the object lives which is
    // to be migrated
    namespace detail {

        // Tracks whether this particular attempt committed before source loss.
        HPX_CXX_EXPORT HPX_EXPORT std::shared_ptr<std::atomic<bool> const>
        migration_commit_receipt(
            naming::gid_type const& id, std::uint64_t attempt);

        // Called on the locality the object is migrated from, after the
        // target locality has created the new instance and before the
        // migration is committed (see hpx::components::testing::
        // set_migration_commit_hook).
        HPX_CXX_EXPORT HPX_EXPORT void call_migration_commit_hook(
            id_type const& to_migrate);

        // trigger the actual migration, returns the id of the migrated object
        // (see migrate_component below)
        template <typename Component, typename DistPolicy>
        future<id_type> migrate_component_postproc(
            std::shared_ptr<Component> const& ptr, id_type const& to_migrate,
            DistPolicy const& policy, std::uint64_t attempt)
        {
            using components::stubs::runtime_support;

            std::uint32_t const pin_count = ptr->pin_count();

            if (pin_count == ~0x0u)
            {
                ptr->unmark_as_migrated(to_migrate);

                return hpx::make_exceptional_future<id_type>(
                    HPX_GET_EXCEPTION(hpx::error::invalid_status,
                        "hpx::components::server::migrate_component",
                        "attempting to migrate an instance of a component "
                        "that was already migrated"));
            }

            if (pin_count != 0)
            {
                ptr->unmark_as_migrated(to_migrate);

                return hpx::make_exceptional_future<id_type>(
                    HPX_GET_EXCEPTION(hpx::error::migration_needs_retry,
                        "hpx::components::server::migrate_component",
                        "attempting to migrate an instance of a component "
                        "that is currently pinned"));
            }

            // This is invoked once the target locality has answered. It runs
            // on a thread of its own, as committing the migration waits for
            // the locality managing the object's id.
            auto on_answer = [ptr, to_migrate, attempt](auto&& f) -> id_type {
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

                // A policy may implement this step differently: the component
                // storage binds the id to itself and returns the id to report
                // to the caller (see component_storage_policy). This instance
                // is deleted, the migration ends without a new binding.
                if constexpr (!std::is_same_v<std::decay_t<decltype(f.get())>,
                                  naming::address>)
                {
                    id_type result = f.get();
                    hpx::detail::mark_ptr_as_migrated(ptr);
                    agas::detail::end_migration(to_migrate, attempt);
                    return result;
                }
                else
                {
                    // The target locality returns the address of the new
                    // instance. Commit the migration: rebind the id to the
                    // new instance and end the migration, atomically. This
                    // instance is kept (frozen) until the commit succeeded,
                    // so the object survives the loss of the target locality
                    // before that.
                    naming::address const new_addr = f.get();

                    // The commit fails if the target locality is known to be
                    // lost (here, or on the locality managing the object's
                    // id), or if the migration was ended meanwhile because
                    // this locality was considered lost (see
                    // parcelset::detail::locality_lost). Any error up to the
                    // commit, including one thrown by the test hook, rolls
                    // the migration back below.
                    bool committed = false;
                    std::exception_ptr error;
                    try
                    {
                        call_migration_commit_hook(to_migrate);

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
                        if (!parcelset::detail::was_locality_lost(
                                naming::get_locality_id_from_gid(
                                    new_addr.locality_)))
#endif
                        {
                            committed =
                                agas::detail::end_migration_with_address(
                                    to_migrate, new_addr, attempt);
                        }
                    }
                    catch (...)
                    {
                        error = std::current_exception();
                    }

                    if (!committed)
                    {
                        // Roll back: the object stays here, as if the target
                        // locality had failed. The migration is ended by the
                        // locality managing the object's id once this error
                        // has reached it, the new instance is destroyed then
                        // (if its locality is still there, see
                        // discard_uncommitted_migration).
                        ptr->unmark_as_migrated(to_migrate);
                        if (error)
                        {
                            std::rethrow_exception(error);
                        }
                        HPX_THROW_EXCEPTION(
                            hpx::error::locality_was_disconnected,
                            "hpx::components::server::migrate_component",
                            "the migration was abandoned, the target locality "
                            "or this locality was considered lost");
                    }

                    // The new instance is used from now on, this one is
                    // deleted once the last shared pointer to it goes out of
                    // scope.
                    hpx::detail::mark_ptr_as_migrated(ptr);
                    return to_migrate;
                }
            };

            return runtime_support::migrate_component_async<Component>(
                policy, ptr, to_migrate)
                .then(launch::async, HPX_MOVE(on_answer));
        }
    }    // namespace detail

    // Returns the id to report to the caller of migrate. The migration was
    // ended on success (and committed if a new instance was created).
    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    future<id_type> migrate_component(id_type const& to_migrate,
        naming::address const& addr, DistPolicy const& policy,
        std::uint64_t attempt)
    {
        // retrieve pointer to object (must be local)
        // NOTE: this does not pin the object
        std::shared_ptr<Component> ptr =
            hpx::detail::get_ptr_for_migration<Component>(addr, to_migrate);

        // 'migration' to same locality as before is a no-op
        if (policy.get_next_target() == hpx::find_here())
        {
            ptr->unmark_as_migrated(to_migrate);
            agas::detail::end_migration(to_migrate, attempt);
            return make_ready_future(to_migrate);
        }

        if constexpr (!traits::component_supports_migration<Component>::call())
        {
            ptr->unmark_as_migrated(to_migrate);
            return hpx::make_exceptional_future<id_type>(
                HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    "hpx::components::server::migrate_component",
                    "attempting to migrate an instance of a component that "
                    "does not support migration"));
        }

        // perform actual migration by sending data over to target locality
        return detail::migrate_component_postproc<Component>(
            ptr, to_migrate, policy, attempt);
    }

    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    struct migrate_component_action
      : ::hpx::actions::action<future<id_type> (*)(id_type const&,
                                   naming::address const&, DistPolicy const&,
                                   std::uint64_t),
            &migrate_component<Component, DistPolicy>,
            migrate_component_action<Component, DistPolicy>>
    {
    };

    // step 1, see below
    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    struct perform_migrate_component_action;

    ///////////////////////////////////////////////////////////////////////////
    // This is step 2 of the migration process
    //
    // This is executed on the locality responsible for managing the address
    // resolution for the given object.
    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
    future<id_type> trigger_migrate_component(id_type const& to_migrate,
        DistPolicy const& policy, hpx::id_type const& id,
        naming::address const& addr, std::uint64_t attempt)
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

        auto const receipt =
            detail::migration_commit_receipt(to_migrate.get_gid(), attempt);
        // force unwrapping of the outer future
        future<id_type> f =
            async(action_type(), id, to_migrate, addr, policy, attempt);

        return f.then(launch::sync, [=](future<id_type>&& fut) {
            // On success the locality the object was migrated from has
            // committed and ended the migration already (see
            // migrate_component above). It must not be ended again: another
            // migration of the object may have begun meanwhile.
            if (!fut.has_exception())
            {
                return fut;
            }

            // Serialize cleanup with commit. The old source can disappear
            // after committing but before its reply reaches this coordinator.
            agas::detail::end_migration(to_migrate, attempt);
            try
            {
                fut.get();    // rethrow exception
            }
            catch (hpx::exception const& e)
            {
                // A receipt proves the binding changed. A surviving source
                // can still report a failure while retiring its old instance.
                if (receipt && receipt->load(std::memory_order_acquire) &&
                    parcelset::is_locality_lost_error(
                        e, naming::get_locality_id_from_id(id)))
                    return hpx::make_ready_future(to_migrate);

                // The object was pinned. The migration was ended above, so
                // it is started again from step 1 on the locality the object
                // lives on ('id'): that begins a new migration in AGAS, by
                // that locality, and waits for the object to be unpinned.
                // Repeating only this step would commit a migration that
                // isn't active anymore, which fails (see
                // agas::end_migration(id, addr)).
                if (e.get_error() == hpx::error::migration_needs_retry)
                {
                    using action_type =
                        perform_migrate_component_action<Component, DistPolicy>;
                    // force unwrapping of the outer future
                    future<id_type> retried =
                        async(action_type(), id, to_migrate, policy);
                    return retried;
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
                                   naming::address const&, std::uint64_t),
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

        using bm_result =
            hpx::tuple<hpx::id_type, naming::address, std::uint64_t>;

        auto begin_migration_op =
            [to_migrate, policy](
                hpx::future<bm_result>&& bmf) -> future<id_type> {
            auto [source, addr, attempt] = bmf.get();    // propagate exceptions

            // AGAS answers with an invalid locality if it didn't begin the
            // migration: this locality was recorded as lost when the
            // request arrived (see parcelset::detail::locality_lost), or
            // the object couldn't be resolved. Nothing is recorded for the
            // migration in AGAS then, so there is nothing to end, and the
            // object mustn't be marked as migrated: nobody would ever
            // unmark it, and it would refuse all requests for good.
            if (!source)
            {
                return hpx::make_exceptional_future<id_type>(
                    HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
                        "hpx::components::server::"
                        "perform_migrate_component",
                        "AGAS didn't begin the migration: this locality "
                        "was recorded as lost, or the object couldn't be "
                        "resolved"));
            }

            // Retrieve a pointer to the object, this pins it. AGAS has given
            // its address, resolving the id would wait for this migration.
            std::shared_ptr<Component> ptr;
            std::exception_ptr error;
            try
            {
                // The object must be local. Another migration may have moved
                // it away, or into a component storage (which is not a
                // locality), while this one was waiting for its turn.
                if (source != hpx::find_here())
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::components::server::perform_migrate_component",
                        "the given component id does not belong to a local "
                        "object");
                }
                ptr = hpx::detail::get_ptr_postproc<Component,
                    hpx::detail::get_ptr_deleter>(addr, to_migrate);
            }
            catch (...)
            {
                error = std::current_exception();
            }

            // This may suspend, which must not be done while handling an
            // exception: the thread may be resumed by another OS thread.
            if (error)
            {
                agas::detail::end_migration(to_migrate, attempt);
                return hpx::make_exceptional_future<id_type>(HPX_MOVE(error));
            }

            // Delay the start of the migration operation until no more
            // actions (threads) are pending or currently running for the
            // given object (until the object is unpinned).
            future<void> trigger_migration = ptr->mark_as_migrated(to_migrate);

            // Unpin the object, will trigger migration if this is the only
            // pin-count.
            ptr.reset();

            // Once the migration is possible (object is not pinned anymore
            // trigger the necessary actions)
            auto migration_op = [=](future<void>&& f) -> future<id_type> {
                // end migration operation in case of error
                if (f.has_exception())
                {
                    agas::detail::end_migration(to_migrate, attempt);
                }

                f.get();    // rethrow exception

                // now trigger 2nd step of migration
                using action_type =
                    trigger_migrate_component_action<Component, DistPolicy>;

                return async(action_type(),
                    naming::get_locality_from_id(to_migrate), to_migrate,
                    policy, source, addr, attempt);
            };

            // run on separate thread
            return trigger_migration.then(
                launch::async, HPX_MOVE(migration_op));
        };

        // Mark the object in AGAS as being migrated first. This waits for any
        // other migration of the object to end. The object must not be pinned
        // meanwhile: the other migration waits until it isn't pinned anymore.
        return agas::detail::begin_migration(to_migrate, true)
            .then(launch::sync, HPX_MOVE(begin_migration_op));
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
