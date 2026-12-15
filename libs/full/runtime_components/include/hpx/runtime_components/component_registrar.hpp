//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/runtime_configuration.hpp>

#include <hpx/runtime_components/component_registry.hpp>

namespace hpx::components::detail {

    /// Registers a component that registers itself (see
    /// traits::component_registers_itself) with the runtime, doing what
    /// HPX_REGISTER_COMPONENT does for other components. Its \a instance is
    /// instantiated by the component's heap (see component_heap_impl), and
    /// constructed during static initialization of every module that can
    /// create the component.
    ///
    /// \tparam Component The component instance type, such as
    ///                   components::component<T>.
    template <typename Component>
    struct component_registrar
    {
        component_registrar(component_registrar const&) = delete;
        component_registrar(component_registrar&&) = delete;
        component_registrar& operator=(component_registrar const&) = delete;
        component_registrar& operator=(component_registrar&&) = delete;

        component_registrar()
        {
            using type_holder = Component::type_holder;
            using registry_type =
                component_registry<Component, factory_state::check>;

            static util::plugin::concrete_factory<component_registry_base,
                registry_type>
                registry;
            register_component_registering_itself(
                get_component_name<type_holder>(),
                &traits::component_type_database<type_holder>::value,
                &registry);
        }

        ~component_registrar() = default;

        // called by the component's heap, to instantiate instance
        component_registrar& instantiate() noexcept
        {
            return *this;
        }

        static component_registrar instance;
    };

    template <typename Component>
    component_registrar<Component> component_registrar<Component>::instance;
}    // namespace hpx::components::detail
