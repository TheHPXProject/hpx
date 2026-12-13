//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/runtime_configuration.hpp>

#include <hpx/runtime_components/component_registry.hpp>

#include <map>
#include <string>

// HPX's own plugin lists, defined in runtime_support.cpp. Components that
// register themselves always register with these, whatever HPX_COMPONENT_NAME
// is where the component is defined: every module that uses a component then
// registers it with the same lists, and no module needs
// HPX_REGISTER_COMPONENT_MODULE.
HPX_DECLARE_FACTORY_STATIC(HPX_MANGLE_NAME(hpx), registry);
HPX_DECLARE_FACTORY_STATIC(HPX_MANGLE_NAME(hpx), factory);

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
    HPX_CXX_EXPORT template <typename Component>
    struct HPX_ALWAYS_EXPORT component_registrar
    {
        component_registrar()
        {
            using type_holder = Component::type_holder;
            using registry_type =
                component_registry<Component, factory_state::check>;

            char const* name = get_component_name<type_holder>();
            record_component_name(
                name, &traits::component_type_database<type_holder>::value);

            static util::plugin::concrete_factory<component_registry_base,
                registry_type>
                factory;
            util::plugin::abstract_factory<component_registry_base>* base =
                &factory;
            HPX_PLUGIN_LIST_NAME(HPX_MANGLE_NAME(hpx), registry)
            ()->insert({name, hpx::any_nonser(base)});

            init_registry_factory(
                {name, &HPX_PLUGIN_LIST_NAME(HPX_MANGLE_NAME(hpx), factory)});
        }

        static component_registrar const instance;
    };

    template <typename Component>
    component_registrar<Component> const
        component_registrar<Component>::instance{};
}    // namespace hpx::components::detail
