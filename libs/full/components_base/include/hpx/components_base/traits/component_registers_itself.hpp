//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::traits {

    /// Evaluates to true if the component type registers itself with the
    /// runtime, so that it needs no \a HPX_REGISTER_COMPONENT. A component
    /// opts in either by specializing this trait, or by declaring a member
    /// type alias that names the component itself:
    ///
    /// \code
    ///     struct counter : hpx::components::component_base<counter>
    ///     {
    ///         using component_registers_itself = counter;
    ///     };
    /// \endcode
    ///
    /// The alias has to name the component, so that a type derived from such
    /// a component doesn't inherit the opt-in.
    HPX_CXX_EXPORT template <typename Component, typename Enable = void>
    struct component_registers_itself : std::false_type
    {
    };

    template <typename Component>
    struct component_registers_itself<Component,
        std::enable_if_t<std::is_same_v<
            typename Component::component_registers_itself, Component>>>
      : std::true_type
    {
    };

    HPX_CXX_EXPORT template <typename Component>
    inline constexpr bool component_registers_itself_v =
        component_registers_itself<Component>::value;
}    // namespace hpx::traits
