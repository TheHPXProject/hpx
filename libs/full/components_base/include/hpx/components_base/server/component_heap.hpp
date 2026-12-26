//  Copyright (c) 2011-2017 Thomas Heller
//  Copyright (c) 2024-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/components_base/macros.hpp>
#include <hpx/components_base/traits/component_registers_itself.hpp>
#include <hpx/modules/static_reinit.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

namespace hpx::components {

    // This is a utility to ensure that there exists exactly one heap per
    // component.
    //
    // This is the customization point and will be defined by the registration
    // macros
    namespace detail {

        HPX_CXX_EXPORT template <typename Component>
        struct HPX_ALWAYS_EXPORT component_heap_impl;

        HPX_CXX_EXPORT template <typename Component>
        HPX_ALWAYS_EXPORT Component::heap_type& component_heap_helper();

        // Registers a component that registers itself with the runtime.
        // Defined in hpx/runtime_components/component_registrar.hpp.
        template <typename Component>
        struct component_registrar;

        // The heap of a component that registers itself, shared by all
        // modules using the component. It depends on the component class
        // only: with hidden visibility, the instance types (component<T>,
        // managed_component<T>) are hidden, and a heap stored in anything
        // depending on them would exist once per module. Exporting the
        // component class (which is needed for its type id to be shared,
        // see traits::component_type_database) makes this one shared, too.
        template <typename Component>
        struct HPX_COMPONENT_REGISTERS_ITSELF_EXPORT component_heap_storage
        {
            inline static std::atomic<void*> heap = nullptr;
        };

        // A component that registers itself (see
        // traits::component_registers_itself) gets its heap here, in place
        // of HPX_REGISTER_COMPONENT_HEAP. Every instance of a component is
        // created and destroyed through its heap, so this is also where the
        // registrar is instantiated: every module that can create the
        // component registers it, and creating it where the registrar isn't
        // defined fails to compile instead of failing at runtime.
        template <typename Component>
            requires(traits::component_registers_itself_v<
                typename Component::type_holder>)
        struct HPX_COMPONENT_REGISTERS_ITSELF_EXPORT
            component_heap_impl<Component>
        {
            using valid = void;

            static Component::heap_type& call()
            {
                static_assert(
                    requires { component_registrar<Component>::instance; },
                    "a component that registers itself can only be created "
                    "where its registrar is defined, include "
                    "hpx/include/components.hpp");

                // instantiates the registrar, which registers the component
                // during static initialization (as with
                // hpx::actions::detail::register_action)
                component_registrar<Component>::instance.instantiate();

                static typename Component::heap_type& heap = shared_heap();
                return heap;
            }

        private:
            // The first module to use the heap provides it, the others use
            // that one.
            static Component::heap_type& shared_heap()
            {
                using heap_type = Component::heap_type;

                std::atomic<void*>& shared = component_heap_storage<
                    typename Component::type_holder>::heap;

                void* heap = shared.load(std::memory_order_acquire);
                if (heap == nullptr)
                {
                    util::reinitializable_static<heap_type> local;
                    if (shared.compare_exchange_strong(heap, &local.get(),
                            std::memory_order_acq_rel,
                            std::memory_order_acquire))
                    {
                        return local.get();
                    }
                }
                return *static_cast<heap_type*>(heap);
            }
        };
    }    // namespace detail

    HPX_CXX_EXPORT template <typename Component>
    Component::heap_type& component_heap()
    {
        if constexpr (requires {
                          typename detail::component_heap_impl<
                              Component>::valid;
                      })
        {
            return detail::component_heap_impl<Component>::call();
        }
        else
        {
            return detail::component_heap_helper<Component>();
        }
    }
}    // namespace hpx::components
