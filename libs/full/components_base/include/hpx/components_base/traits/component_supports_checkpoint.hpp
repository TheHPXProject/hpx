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
    /// checkpoint without knowing their type (see
    /// hpx::components::checkpoint_support).
    ///
    /// A component decides this with a static member function
    /// supports_checkpoint(). Without one, all components that support
    /// migration and that have a serialization function can be saved: a
    /// migration needs the same.
    HPX_CXX_EXPORT template <typename Component, typename Enable = void>
    struct component_supports_checkpoint
    {
        static constexpr bool call() noexcept
        {
            if constexpr (requires { Component::supports_checkpoint(); })
            {
                return Component::supports_checkpoint();
            }
            else if constexpr (component_supports_migration<Component>::call())
            {
                // Migratable components that are never migrated don't need a
                // serialization function, such a type must still compile.
                return hpx::serialization::access::has_serialize_v<Component> ||
                    has_serialize_adl_v<Component> ||
                    is_intrusive_polymorphic_v<Component> ||
                    is_nonintrusive_polymorphic_v<Component>;
            }
            else
            {
                return false;
            }
        }
    };
}    // namespace hpx::traits
