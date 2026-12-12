//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// PROTOTYPE, not for upstream as is. Registers a component without
// HPX_REGISTER_COMPONENT, using only templates and HPX's existing runtime
// registration functions. It lives outside of HPX to show that no change to
// HPX is needed for the basic mechanism.
//
// What HPX_REGISTER_COMPONENT(component<T>, name) does, and what replaces it:
//
//  1. HPX_REGISTER_COMPONENT_HEAP: explicit specialization of
//     component_heap_helper. Replaced by a constrained partial specialization
//     of detail::component_heap_impl (an existing customization point).
//  2. HPX_DEFINE_GET_COMPONENT_TYPE: explicit specialization of
//     component_type_database<T>::get/set. Replaced by a partial
//     specialization of component_type_database (it has an Enable parameter).
//  3. HPX_DEFINE_COMPONENT_NAME / HPX_DEFINE_COMPONENT_MODULE_NAME: explicit
//     specializations of function templates. Not needed here because the
//     registry below computes the name itself. Upstream, these would need
//     default definitions (reflection builds already have one).
//  4. HPX_REGISTER_COMPONENT_REGISTRY + HPX_REGISTER_COMPONENT_FACTORY: static
//     objects that put the registry into the module's plugin list. Replaced
//     by an inline static data member of a class template, instantiated when
//     the component's constructor is.

#pragma once

#include <hpx/config.hpp>
#include <hpx/include/components.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/runtime_configuration.hpp>

#include <cstdio>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <vector>

// The per-module plugin lists. Their names depend only on the module, not on
// the component, so templates can use them. HPX defines these for every
// executable already.
HPX_DECLARE_FACTORY_STATIC(HPX_PLUGIN_COMPONENT_PREFIX, registry);
HPX_DECLARE_FACTORY_STATIC(HPX_PLUGIN_COMPONENT_PREFIX, factory);

namespace macro_free {

    template <typename Derived>
    struct component_base;

    // Opt-in: only types deriving directly from macro_free::component_base.
    // A type deriving from such a component inherits the tag but doesn't
    // match it, so it isn't registered by accident.
    template <typename T>
    inline constexpr bool is_macro_free_component_v = false;

    template <typename T>
        requires requires { typename T::macro_free_tag; }
    inline constexpr bool is_macro_free_component_v<T> =
        std::is_same_v<typename T::macro_free_tag, T>;

    // Component name derived from the mangled type name. Only stable within
    // one executable, so all localities must run the same binary (the same
    // assumption as hpx::async<&f>). Plugin names are lower case, so every
    // character other than [a-z0-9] is hex encoded to keep names unique.
    template <typename T>
    char const* component_name()
    {
        static std::string const name = [] {
            std::string result = "macro_free_";
            for (unsigned char const c : std::string(typeid(T).name()))
            {
                if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                {
                    result += static_cast<char>(c);
                }
                else
                {
                    char buffer[4];
                    std::snprintf(buffer, sizeof(buffer), "_%02x", c);
                    result += buffer;
                }
            }
            return result;
        }();
        return name.c_str();
    }

    // Same as hpx::components::component_registry, but takes the name from
    // component_name<> instead of get_component_name<>.
    template <typename Component>
    struct component_registry : hpx::components::component_registry_base
    {
        using type_holder = Component::type_holder;

        bool get_component_info(std::vector<std::string>& fillini,
            std::string const& filepath, bool is_static = false) override
        {
            hpx::components::detail::get_component_info(fillini, filepath,
                is_static, component_name<type_holder>(), HPX_COMPONENT_STRING,
                hpx::components::factory_state::check,
                hpx::traits::component_config_data<Component>::call());
            return true;
        }

        void register_component_type() override
        {
            namespace components = hpx::components;
            using base_type_holder = Component::base_type_holder;

            char const* name = component_name<type_holder>();
            bool const enabled = components::detail::is_component_enabled(name);

            components::component_type type =
                components::get_component_type<type_holder>();
            components::component_type const base_type =
                components::get_component_type<base_type_holder>();
            if (components::to_int(components::component_enum_type::invalid) ==
                type)
            {
                type = components::detail::get_agas_component_type(
                    name, nullptr, base_type, enabled);
                components::set_component_type<type_holder>(type);
            }
            components::enabled(type) = enabled;
            components::deleter(type) =
                &components::server::template destroy<Component>;
        }
    };

    // Puts the registry into the module's plugin list during static
    // initialization, like HPX_REGISTER_COMPONENT_REGISTRY and
    // HPX_REGISTER_COMPONENT_FACTORY do.
    template <typename Component>
    struct registrar
    {
        registrar()
        {
            char const* name =
                component_name<typename Component::type_holder>();

            static hpx::util::plugin::concrete_factory<
                hpx::components::component_registry_base,
                component_registry<Component>>
                factory;
            hpx::util::plugin::abstract_factory<
                hpx::components::component_registry_base>* base = &factory;

            HPX_PLUGIN_LIST_NAME(HPX_PLUGIN_COMPONENT_PREFIX, registry)
            ()->insert({name, hpx::any_nonser(base)});

            hpx::components::init_registry_factory({name,
                &HPX_PLUGIN_LIST_NAME(HPX_PLUGIN_COMPONENT_PREFIX, factory)});
        }
    };

    /// Base class for components that need no registration macro. Use it in
    /// place of hpx::components::component_base.
    ///
    /// The state shared by all modules that use a component (its type id,
    /// heap and registrar) is kept in static data members of class templates
    /// with default visibility. With -fvisibility=hidden every shared library
    /// would otherwise get its own copy, and only one of them would be given
    /// the component type (this is what HPX_ALWAYS_EXPORT does for the
    /// macros). Static locals in inline member functions are not enough, as
    /// -fvisibility-inlines-hidden still duplicates them.
    template <typename Derived>
    struct HPX_ALWAYS_EXPORT component_base
      : hpx::components::component_base<Derived>
    {
        using macro_free_tag = Derived;

        component_base() noexcept
        {
            // odr-use the registrar so that it is instantiated, and with it
            // its static initialization, in every program that can create
            // this component.
            static_cast<void>(&registration);
        }

    private:
        inline static registrar<hpx::components::component<Derived>>
            registration{};
    };
}    // namespace macro_free

// Replaces HPX_DEFINE_GET_COMPONENT_TYPE
template <typename T>
struct HPX_ALWAYS_EXPORT hpx::traits::component_type_database<T,
    std::enable_if_t<macro_free::is_macro_free_component_v<T>>>
{
    inline static components::component_type value =
        to_int(components::component_enum_type::invalid);

    static components::component_type get() noexcept
    {
        return value;
    }

    static void set(components::component_type const type)
    {
        value = type;
    }
};

// Replaces HPX_REGISTER_COMPONENT_HEAP
template <typename Component>
    requires(
        macro_free::is_macro_free_component_v<typename Component::wrapped_type>)
struct HPX_ALWAYS_EXPORT hpx::components::detail::component_heap_impl<Component>
{
    using valid = void;

    // a static data member, not a static local in call(), so that all modules
    // share one heap (see macro_free::component_base)
    inline static typename Component::heap_type heap;

    static Component::heap_type& call()
    {
        return heap;
    }
};
