//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file migrate_component.hpp

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>

#include <hpx/runtime_distributed/server/migrate_component.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::components {

    /// Migrate the given component to the specified target locality
    ///
    /// The function \a migrate<Component> will migrate the component
    /// referenced by \a to_migrate to the locality specified with
    /// \a target_locality. It returns a future referring to the migrated
    /// component instance.
    ///
    /// \param to_migrate      [in] The client side representation of the
    ///                        component to migrate.
    /// \param policy          [in] A distribution policy which will be used to
    ///                        determine the locality to migrate this object to.
    ///
    /// \tparam  Component     Specifies the component type of the
    ///                        component to migrate.
    /// \tparam  DistPolicy    Specifies the distribution policy to use to
    ///                        determine the destination locality.
    ///
    /// \returns A future representing the global id of the migrated
    ///          component instance. This should be the same as \a migrate_to.
    ///
    HPX_CXX_EXPORT template <typename Component, typename DistPolicy>
        requires(traits::is_component_v<Component> &&
            traits::is_distribution_policy_v<DistPolicy>)
    future<hpx::id_type> migrate(hpx::id_type const& to_migrate,
        [[maybe_unused]] DistPolicy const& policy)
    {
#if defined(HPX_HAVE_NETWORKING)
        using action_type =
            server::perform_migrate_component_action<Component, DistPolicy>;

        // Invoke the action on the locality the object lives on. The call is
        // made from here, not forwarded by the locality managing the object's
        // id (as hpx::detail::async_colocated does): only a call made from
        // here fails with locality_was_disconnected if the object's locality
        // is lost while the migration is in progress.
        auto migrate_from = [to_migrate, policy](hpx::id_type const& locality) {
            return hpx::async<action_type>(locality, to_migrate, policy);
        };

        auto locality = agas::get_colocation_id(to_migrate);
        if (locality.has_value())
        {
            return migrate_from(HPX_MOVE(locality).get_value());
        }

        return locality.get_future().then(hpx::launch::sync,
            [migrate_from = HPX_MOVE(migrate_from)](
                hpx::future<hpx::id_type>&& f) {
                return migrate_from(f.get());
            });
#else
        return hpx::make_ready_future(to_migrate);
#endif
    }

    /// Migrate the given component to the specified target locality
    ///
    /// The function \a migrate<Component> will migrate the component
    /// referenced by \a to_migrate to the locality specified with
    /// \a target_locality. It returns a future referring to the migrated
    /// component instance.
    ///
    /// \param to_migrate      [in] The client side representation of the
    ///                        component to migrate.
    /// \param policy          [in] A distribution policy which will be used to
    ///                        determine the locality to migrate this object to.
    ///
    /// \tparam  Derived       Specifies the component type of the
    ///                        component to migrate.
    /// \tparam  DistPolicy    Specifies the distribution policy to use to
    ///                        determine the destination locality.
    ///
    /// \returns A future representing the global id of the migrated
    ///          component instance. This should be the same as \a migrate_to.
    ///
    HPX_CXX_EXPORT template <typename Derived, typename Stub, typename Data,
        typename DistPolicy>
        requires(traits::is_distribution_policy_v<DistPolicy>)
    Derived migrate(client_base<Derived, Stub, Data> const& to_migrate,
        DistPolicy const& policy)
    {
        using component_type =
            typename client_base<Derived, Stub, Data>::server_component_type;
        return Derived(migrate<component_type>(to_migrate.get_id(), policy));
    }

    /// \cond NODETAIL
    // overload to be used for polymorphic objects
    HPX_CXX_EXPORT template <typename Component, typename Derived,
        typename Stub, typename Data, typename DistPolicy>
        requires(traits::is_distribution_policy_v<DistPolicy>)
    Derived migrate(client_base<Derived, Stub, Data> const& to_migrate,
        DistPolicy const& policy)
    {
        return Derived(migrate<Component>(to_migrate.get_id(), policy));
    }
    /// \endcond

    /// Migrate the component with the given id to the specified target locality
    ///
    /// The function \a migrate<Component> will migrate the component
    /// referenced by \a to_migrate to the locality specified with
    /// \a target_locality. It returns a future referring to the migrated
    /// component instance.
    ///
    /// \param to_migrate      [in] The global id of the component to migrate.
    /// \param target_locality [in] The locality where the component should be
    ///                        migrated to.
    ///
    /// \tparam  Component     Specifies the component type of the
    ///          component to migrate.
    ///
    /// \returns A future representing the global id of the migrated
    ///          component instance. This should be the same as \a migrate_to.
    ///
    HPX_CXX_EXPORT template <typename Component>
        requires(traits::is_component_v<Component>)
    future<hpx::id_type> migrate(
        hpx::id_type const& to_migrate, hpx::id_type const& target_locality)
    {
        return migrate<Component>(to_migrate, hpx::target(target_locality));
    }

    /// Migrate the given component to the specified target locality
    ///
    /// The function \a migrate<Component> will migrate the component
    /// referenced by \a to_migrate to the locality specified with
    /// \a target_locality. It returns a future referring to the migrated
    /// component instance.
    ///
    /// \param to_migrate      [in] The client side representation of the
    ///                        component to migrate.
    /// \param target_locality [in] The id of the locality to migrate
    ///                        this object to.
    ///
    /// \tparam  Derived       Specifies the component type of the
    ///                        component to migrate.
    ///
    /// \returns A client side representation of representing of the migrated
    ///          component instance. This should be the same as \a migrate_to.
    ///
    HPX_CXX_EXPORT template <typename Derived, typename Stub, typename Data>
    Derived migrate(client_base<Derived, Stub, Data> const& to_migrate,
        hpx::id_type const& target_locality)
    {
        using component_type =
            typename client_base<Derived, Stub, Data>::server_component_type;
        return Derived(
            migrate<component_type>(to_migrate.get_id(), target_locality));
    }

    /// \cond NODETAIL
    // overload to be used for polymorphic objects
    HPX_CXX_EXPORT template <typename Component, typename Derived,
        typename Stub, typename Data>
    Derived migrate(client_base<Derived, Stub, Data> const& to_migrate,
        hpx::id_type const& target_locality)
    {
        return Derived(
            migrate<Component>(to_migrate.get_id(), target_locality));
    }
    /// \endcond
}    // namespace hpx::components

#endif
