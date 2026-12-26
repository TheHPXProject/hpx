//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2017      Thomas Heller
//  Copyright (c) 2011      Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/runtime_configuration.hpp>

#include <hpx/runtime_components/macros.hpp>
#include <hpx/runtime_components/server/save_component.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::components {

    namespace detail {

        HPX_EXPORT void get_component_info(std::vector<std::string>& fillini,
            std::string const& filepath, bool is_static, char const* name,
            char const* component_string, factory_state state,
            char const* more);

        HPX_EXPORT bool is_component_enabled(char const* name);

        // Registers a component that registers itself (see
        // traits::component_registers_itself) with HPX's own plugin lists,
        // as HPX_REGISTER_COMPONENT does for other components (see
        // component_registrar).
        //
        // The name is recorded along with the address of the component's
        // type id. Two different type ids under one name mean either two
        // component types with the same name, or one component type whose
        // type id isn't shared by the modules that use it. The plugin lists
        // ignore letter case, so names that differ in case only are the same
        // name. Only one of the components makes it into the plugin lists,
        // so the conflict is recorded here, during static initialization,
        // and reported when the registry registers the component with the
        // runtime (see verify_component_name).
        HPX_EXPORT void register_component_registering_itself(char const* name,
            void const* type_id_address,
            util::plugin::abstract_factory<component_registry_base>* registry);
        HPX_EXPORT void verify_component_name(char const* name);
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// The \a component_registry provides a minimal implementation of a
    /// component's registry. If no additional functionality is required this
    /// type can be used to implement the full set of minimally required
    /// functions to be exposed by a component's registry instance.
    ///
    /// \tparam Component   The component type this registry should be
    ///                     responsible for.
    HPX_CXX_EXPORT template <typename Component, factory_state state>
    struct component_registry : component_registry_base
    {
        /// \brief Return the ini-information for all contained components
        ///
        /// \param fillini  [in] The module is expected to fill this vector
        ///                 with the ini-information (one line per vector
        ///                 element) for all components implemented in this
        ///                 module.
        /// \param filepath
        /// \param is_static
        ///
        /// \return Returns \a true if the parameter \a fillini has been
        ///         successfully initialized with the registry data of all
        ///         implemented in this module.
        bool get_component_info(std::vector<std::string>& fillini,
            std::string const& filepath, bool is_static = false) override
        {
            using type_holder = Component::type_holder;

            char const* name = get_component_name<type_holder>();
            char const* more = traits::component_config_data<Component>::call();
            detail::get_component_info(fillini, filepath, is_static, name,
                get_component_module_name<Component>(), state, more);
            return true;
        }

        /// \brief Enables this type of registry and sets its destroy mechanism
        void register_component_type() override
        {
            using type_holder = typename Component::type_holder;
            using base_type_holder = typename Component::base_type_holder;

            char const* name = get_component_name<type_holder>();
            if constexpr (traits::component_registers_itself_v<type_holder>)
            {
                detail::verify_component_name(name);
            }

            bool const enabled = detail::is_component_enabled(name);

            component_type type = components::get_component_type<type_holder>();
            component_type const base_type =
                components::get_component_type<base_type_holder>();
            if (to_int(hpx::components::component_enum_type::invalid) == type)
            {
                // First call to get_component_type, ask AGAS for a unique id.
                try
                {
                    type = detail::get_agas_component_type(name,
                        components::get_component_base_name<type_holder>(),
                        base_type, enabled);
                }
                catch (hpx::exception const& e)
                {
                    if (e.get_error() != hpx::error::duplicate_component_id)
                    {
                        throw;
                    }

                    // Each module that registers a component has its own
                    // copy of the component's data (heap, type id), which is
                    // shared between modules only on some platforms. Name the
                    // module that registers the component a second time.
                    HPX_THROW_EXCEPTION(hpx::error::duplicate_component_id,
                        "component_registry::register_component_type",
                        "the component '{}' could not be registered by module "
                        "'{}': it is already registered on this locality, "
                        "probably by another module (the executable or a "
                        "library) that registers the same component type; a "
                        "component type must be registered in exactly one "
                        "module, other modules should only use its "
                        "declaration",
                        name, get_component_module_name<Component>());
                }
                components::set_component_type<type_holder>(type);
            }
            components::enabled(type) = enabled;
            if constexpr (traits::component_supports_migration<
                              type_holder>::call())
            {
                components::pinner(type) =
                    &components::pinned_ptr::create<type_holder>;
            }
            components::deleter(type) = &server::template destroy<Component>;

            // Components are serialized as the type the user has written. A
            // type that can be saved can be re-created from what was saved,
            // knowing only its type at run time.
            if constexpr (traits::component_supports_checkpoint<
                              type_holder>::call())
            {
                components::saver(type) =
                    &server::template save_component<type_holder>;
                components::loader(type) =
                    &server::template load_component<type_holder>;
            }
        }
    };
}    // namespace hpx::components
