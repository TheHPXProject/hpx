//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components_base/traits/component_supports_migration.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::traits {

    ///////////////////////////////////////////////////////////////////////////
    /// Whether instances of the given component type can be saved to a
    /// checkpoint without knowing their type: they are serialized like for a
    /// migration, while their actions are held back, but go on living (see
    /// hpx::components::server::save_component).
    ///
    /// This holds for all components that support migration and that have a
    /// serialization function. A migratable component can opt out with a
    /// static member function supports_checkpoint() that returns false.
    HPX_CXX_EXPORT template <typename Component, typename Enable = void>
    struct component_supports_checkpoint
    {
        static constexpr bool call() noexcept
        {
            if constexpr (!component_supports_migration<Component>::call())
            {
                return false;
            }
            else if constexpr (requires { Component::supports_checkpoint(); })
            {
                return Component::supports_checkpoint();
            }
            else
            {
                // Migratable components that are never migrated don't need a
                // serialization function, such a type must still compile.
                return hpx::serialization::access::has_serialize_v<Component> ||
                    has_serialize_adl_v<Component> ||
                    is_intrusive_polymorphic_v<Component> ||
                    is_nonintrusive_polymorphic_v<Component>;
            }
        }
    };
}    // namespace hpx::traits
