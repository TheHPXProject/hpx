//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/components_base/macros.hpp>
#include <hpx/components_base/traits/component_registers_itself.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::components {

    HPX_CXX_EXPORT using component_type = std::int32_t;
}    // namespace hpx::components

namespace hpx::traits {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Component, typename Enable = void>
    struct component_type_database
    {
        // components::component_invalid is defined as -1
        inline static components::component_type value = -1;

        HPX_ALWAYS_EXPORT static components::component_type get() noexcept;
        HPX_ALWAYS_EXPORT static void set(components::component_type);
    };

    // A component that registers itself (see component_registers_itself)
    // gets its type id here, in place of HPX_DEFINE_GET_COMPONENT_TYPE. The
    // type is exported so that the modules using the component share the type
    // id, which needs the component class itself to be exported too when
    // building with hidden visibility.
    template <typename Component>
    struct HPX_COMPONENT_REGISTERS_ITSELF_EXPORT
        component_type_database<Component,
            std::enable_if_t<component_registers_itself_v<Component>>>
    {
        // components::component_invalid is defined as -1
        inline static components::component_type value = -1;

        static components::component_type get() noexcept
        {
            return value;
        }

        static void set(components::component_type const type)
        {
            value = type;
        }
    };

    template <typename Component, typename Enable>
    struct component_type_database<Component const, Enable>
      : component_type_database<Component, Enable>
    {
    };
}    // namespace hpx::traits
