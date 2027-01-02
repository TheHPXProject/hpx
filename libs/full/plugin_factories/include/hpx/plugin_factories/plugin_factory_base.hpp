//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/plugin_factories/macros.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::plugins {

    ///////////////////////////////////////////////////////////////////////////
    /// The \a plugin_factory_base has to be used as a base class for all
    /// plugin factories.
    HPX_CXX_EXPORT struct HPX_EXPORT plugin_factory_base
    {
        virtual ~plugin_factory_base() = default;

        /// \brief Return the handle of the library the factory was loaded
        ///        from
        ///
        /// A factory of a dynamically loaded plugin is an object of the
        /// plugin's library, and keeps it loaded. Whoever releases the last
        /// reference to a factory holds a copy of this handle while doing so:
        /// the destructor of the factory is code of that library, which must
        /// not be unloaded before the destructor has returned.
        ///
        /// \returns The handle. For a factory of a static plugin it is a
        ///          handle with a deleter that does nothing, as the plugin
        ///          layer creates those the same way; it is empty only for a
        ///          factory that the plugin layer didn't create. Neither
        ///          says whether the plugin is static.
        [[nodiscard]] util::plugin::dll_handle get_module() const
        {
            // The plugin layer creates the factory as a plugin_wrapper,
            // which derives from both the factory type and the holder of the
            // handle (see hpx::util::plugin::plugin_wrapper). A cross-cast
            // finds the holder without a virtual function, so that the layout
            // of this class stays the same for plugins built before.
            if (auto const* holder = dynamic_cast<
                    util::plugin::detail::dll_handle_holder const*>(this))
            {
                return holder->get_dll_handle();
            }
            return {};
        }
    };
}    // namespace hpx::plugins

namespace hpx::util::plugin {

    ///////////////////////////////////////////////////////////////////////////
    // The following specialization of the virtual_constructor template defines
    // the argument list for the constructor of the concrete component factory
    // (derived from the component_factory_base above). This magic is needed
    // because we use hpx::plugin for the creation of instances of derived types
    // using the component_factory_base virtual base class only (essentially
    // implementing a virtual constructor).
    //
    // All derived component factories have to expose a constructor with the
    // matching signature. For instance:
    //
    //     class my_factory : public plugin_factory_base { public:
    //         my_factory (hpx::util::section const*,
    //              hpx::util::section const*, bool)
    //         {}
    //     };
    //
    template <>
    struct virtual_constructor<hpx::plugins::plugin_factory_base>
    {
        using type = hpx::util::pack<hpx::util::section const*,
            hpx::util::section const*, bool>;
    };
}    // namespace hpx::util::plugin
