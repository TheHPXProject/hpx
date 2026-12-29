//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Creating the new instance of a migrated object, moved here from
// runtime_support (runtime_distributed) so that the functions registered for
// each component type (see component_registry) can use it as well.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming_base.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <utility>
#endif

namespace hpx::components::server {

    namespace detail {

        // A migrated object is created on its new locality before the
        // locality managing its id (the AGAS home of the id) has rebound the
        // id to it. The migration may still fail after the new instance was
        // created: if the old locality is lost before it has reported the
        // success, or if it has given up on this locality (e.g. because it
        // was disconnected from it). The new instance is not reachable then,
        // as the id was never bound to it, and it has to be destroyed.
        //
        // This asks the AGAS home of the id where the object lives once the
        // migration is over: the resolution of the id is held back there
        // until the migration has ended (see primary_namespace::
        // begin_migration). If the id is bound to the new instance, the
        // migration was committed and nothing is to be done. If it is bound
        // to another address, the migration was abandoned and the new
        // instance is destroyed, but only if it is still here under this
        // address (it may have been migrated away or destroyed meanwhile if
        // the answer was delayed). If the id can't be resolved (it was
        // released, or the AGAS home is gone), the new instance is left
        // alone.
        //
        // The answer comes only once no migration of the object is in
        // progress anymore. The migration may have been committed, and the
        // object migrated away and back here by later migrations meanwhile.
        // The instance created by the last of them may have been given the
        // same address as this one. The address doesn't tell them apart, the
        // state of the new instance (held by the caller) does: it is not given
        // to another instance as long as it is held.
        HPX_CXX_EXPORT template <typename Component, typename Data>
        void discard_uncommitted_migration(naming::gid_type const& gid,
            naming::address const& addr, Data const& data)
        {
            // The locality managing the id has to be asked, the cache may still
            // hold an address from before this migration.
            naming::gid_type uncached_gid = gid;
            naming::detail::set_dont_store_in_cache(uncached_gid);

            naming::address current;
            try
            {
                current = agas::resolve(launch::sync,
                    hpx::id_type(uncached_gid,
                        hpx::id_type::management_type::unmanaged));
            }
            catch (...)
            {
                return;    // leave the new instance alone
            }

            if (!current ||
                (current.locality_ == addr.locality_ &&
                    current.address_ == addr.address_))
            {
                return;    // the migration was committed
            }

            // The migration was abandoned. Mark the new instance as migrated
            // (it doesn't release its id when it is destroyed then), as long
            // as it is still here under the same address. Parcels which reach
            // this locality for the object are forwarded from then on (to
            // wherever the id is bound to).
            //
            // Both is done in one step, while the AGAS lock is held: the object
            // may be migrated to this locality again at any time. The instance
            // created by that migration must not be marked instead of this one,
            // all parcels for the object would be sent around forever.
            auto* p = get_lva<Component>::call(addr.address_);
            bool const discard = agas::mark_as_migrated(
                gid, addr.address_, [p, &data]() -> bool {
                    // Leave another instance at the same address alone, it
                    // was created by a later migration (see above).
                    if (p->migration_data() != data)
                    {
                        return false;
                    }

                    // Nothing should be running on the new instance, it was
                    // not reachable. Leave it alone if something does.
                    if (p->pin_count() != 0)
                    {
                        return false;
                    }
                    p->mark_as_migrated();
                    return true;
                });

            if (!discard)
            {
                return;
            }

            LRT_(warning).format("discarding the new instance of component {} "
                                 "on locality {}, its migration was abandoned",
                gid, agas::get_locality_id());

            components::deleter(addr.type_)(gid, addr);
        }
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // Creates the new instance of a migrated object on this locality, with
    // the object's id assigned to it, and returns its address. This is step 3b
    // of a migration (see runtime_support::migrate_component_to_here and
    // migrate_component.hpp), and the re-creation of a stored object from its
    // serialized state (see load_component). The id is not rebound to the new
    // instance here: the locality managing the id does that once it has
    // learnt about the success, which commits the migration. If the migration
    // isn't committed, the new instance is discarded (see
    // detail::discard_uncommitted_migration).
    HPX_CXX_EXPORT template <typename Component>
    naming::address create_migrated_here(
        std::shared_ptr<Component> const& p, naming::gid_type const& to_migrate)
    {
        components::component_type const type =
            components::get_component_type<typename Component::wrapped_type>();

        // create a local instance by copying the bits, the id is assigned to
        // it but not rebound in AGAS
        naming::gid_type migrated_id = to_migrate;

        using wrapping_type = Component::wrapping_type;
        typename wrapping_type::derived_type* new_instance = nullptr;

        naming::gid_type id = create_migrated<wrapping_type>(
            migrated_id, reinterpret_cast<void**>(&new_instance), HPX_MOVE(*p));

        // sanity checks
        if (!id || new_instance == nullptr)
        {
            // we should not get here (id should not be invalid)
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "components::server::create_migrated_here",
                "could not create copy of given component");
        }
        if (id != migrated_id)
        {
            // we should not get here either (the ids should be the same)
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "components::server::create_migrated_here",
                "could not create copy of given component (the new id is "
                "different from the original id)");
        }

        LRT_(info).format(
            "successfully migrated component {} of type: {} to locality: {}",
            id, components::get_component_type_name(type),
            agas::get_locality_id());

        naming::address const addr = new_instance->get_current_address();

        // Destroy the new instance if the migration is not committed (see
        // above). This waits for the end of the migration, so it runs on a
        // thread of its own. The id keeps its internal bits, AGAS holds back
        // the resolution of migratable ids only.
        naming::gid_type unmanaged_id = id;
        naming::detail::strip_credits_from_gid(unmanaged_id);
        auto discard = [unmanaged_id, addr,
                           data = new_instance->migration_data()]() {
            detail::discard_uncommitted_migration<
                typename wrapping_type::derived_type>(unmanaged_id, addr, data);
        };

        // At this point the object has been fully migrated. Record its current
        // LVA so parcels resolved before an earlier migration can be rejected.
        // No parcels reach the new instance before the migration is committed,
        // as the id is still bound to the old instance until then.
        //
        // The cleanup above is started only after this, also if it fails: the
        // migration may have been ended already (if the old locality was
        // lost), the cleanup would delete the new instance right away, while
        // it is still used here. It also has to see the LVA recorded here, so
        // that marking the instance as migrated is not undone by this.
        std::exception_ptr error;
        try
        {
            // Inform the newly created component that it has been migrated.
            // It isn't reachable through its id yet (see above), and AGAS
            // holds no lock here, so on_migrated() may suspend, and it may
            // throw: the migration fails then, and the new instance is
            // discarded.
            new_instance->on_migrated();
        }
        catch (...)
        {
            error = std::current_exception();
        }

        // The LVA is recorded also if on_migrated() threw: if this locality
        // hosted the object before, AGAS may still record it as migrated
        // from here, and the cleanup would then take the new instance for
        // one that was migrated away and leave it alone (see
        // discard_uncommitted_migration).
        try
        {
            agas::unmark_as_migrated(id, addr.address_, {});
        }
        catch (...)
        {
            if (!error)
            {
                error = std::current_exception();
            }
        }

        hpx::post(HPX_MOVE(discard));
        if (error)
        {
            std::rethrow_exception(error);
        }

        return addr;
    }
}    // namespace hpx::components::server
