//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2011      Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file runtime_fwd.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/runtime_distributed/find_all_localities.hpp>
#include <hpx/runtime_distributed/find_here.hpp>
#include <hpx/runtime_distributed/get_locality_name.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <string>
#include <type_traits>
#endif

namespace hpx {

    HPX_CXX_EXPORT class HPX_EXPORT runtime_distributed;

    HPX_CXX_EXPORT HPX_EXPORT runtime_distributed& get_runtime_distributed();
    HPX_CXX_EXPORT HPX_EXPORT runtime_distributed*&
    get_runtime_distributed_ptr();

    /// The function \a get_locality returns a reference to the locality prefix
    HPX_CXX_EXPORT HPX_EXPORT naming::gid_type const& get_locality();
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Start all active performance counters, optionally naming the
    ///        section of code
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     The active counters are those which have been specified on
    ///           the command line while executing the application (see command
    ///           line option \--hpx:print-counter)
    HPX_CXX_EXPORT HPX_EXPORT void start_active_counters(
        error_code& ec = throws);

    /// \brief Resets all active performance counters.
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     The active counters are those which have been specified on
    ///           the command line while executing the application (see command
    ///           line option \--hpx:print-counter)
    HPX_CXX_EXPORT HPX_EXPORT void reset_active_counters(
        error_code& ec = throws);

    /// \brief Re-initialize all active performance counters.
    ///
    /// \param reset [in] Reset the current values before re-initializing
    ///           counters (default: true)
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     The active counters are those which have been specified on
    ///           the command line while executing the application (see command
    ///           line option \--hpx:print-counter)
    HPX_CXX_EXPORT HPX_EXPORT void reinit_active_counters(
        bool reset = true, error_code& ec = throws);

    /// \brief Stop all active performance counters.
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     The active counters are those which have been specified on
    ///           the command line while executing the application (see command
    ///           line option \--hpx:print-counter)
    HPX_CXX_EXPORT HPX_EXPORT void stop_active_counters(
        error_code& ec = throws);

    /// \brief Evaluate and output all active performance counters, optionally
    ///        naming the point in code marked by this function.
    ///
    /// \param reset       [in] this is an optional flag allowing to reset
    ///                    the counter value after it has been evaluated.
    /// \param description [in] this is an optional value naming the point in
    ///                    the code marked by the call to this function.
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     The output generated by this function is redirected to the
    ///           destination specified by the corresponding command line
    ///           options (see \--hpx:print-counter-destination).
    ///
    /// \note     The active counters are those which have been specified on
    ///           the command line while executing the application (see command
    ///           line option \--hpx:print-counter)
    HPX_CXX_EXPORT HPX_EXPORT void evaluate_active_counters(bool reset = false,
        char const* description = nullptr, error_code& ec = throws);

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Create an instance of a binary filter plugin
    ///
    /// \param binary_filter_type [in] The type of the binary filter to create
    /// \param compress     [in] The created filter should support compression
    /// \param next_filter  [in] Use this as the filter to dispatch the
    ///                     invocation into.
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise it throws an instance of
    ///           hpx::exception.
    HPX_CXX_EXPORT HPX_EXPORT serialization::binary_filter*
    create_binary_filter(char const* binary_filter_type, bool compress,
        serialization::binary_filter* next_filter = nullptr,
        error_code& ec = throws);

    namespace detail {

        // The lookup of a loaded plugin's factory in the runtime, untyped; see
        // hpx::get_plugin_factory, which casts the result to the factory type
        // the caller asks for.
        HPX_CXX_EXPORT HPX_EXPORT std::shared_ptr<plugins::plugin_factory_base>
        get_plugin_factory(std::string const& name, error_code& ec);
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Return the factory of a plugin loaded on this locality
    ///
    /// The runtime loads the plugins named in the configuration (the sections
    /// hpx.plugins.<name>) at startup. The kinds of plugins HPX knows are
    /// created through functions of their own, for instance
    /// \a create_binary_filter. This function gives the factory of any loaded
    /// plugin, so that an application can define kinds of plugins of its
    /// own: their factory base class derives from
    /// \a hpx::plugins::plugin_factory_base, and this function casts the
    /// factory to it. For instance, with a factory base class
    ///
    /// \code
    ///     struct my_factory_base : hpx::plugins::plugin_factory_base
    ///     {
    ///         virtual my_plugin* create(int arg) = 0;
    ///     };
    ///
    ///     auto f = hpx::get_plugin_factory<my_factory_base>("my_plugin");
    ///     my_plugin* p = f->create(42);
    /// \endcode
    ///
    /// The cast is a dynamic_cast across shared libraries: the type
    /// information of \a Factory has to be the same in the application and in
    /// the plugin's library, which means that \a Factory has to be exported
    /// from the library that defines it.
    ///
    /// The returned pointer keeps the plugin's library loaded, also after the
    /// runtime has stopped. The objects the factory creates are code of that
    /// library as well, but nothing keeps it loaded for them: whoever keeps
    /// such an object longer than the factory keeps a copy of
    /// \a plugin_factory_base::get_module() with it, and releases the object
    /// first.
    ///
    /// \tparam Factory The factory base class of the kind of plugins, derived
    ///          from \a hpx::plugins::plugin_factory_base. Without it, the
    ///          factory is returned as \a hpx::plugins::plugin_factory_base.
    ///
    /// \param name [in] The name of the plugin: the <name> of its section
    ///             hpx.plugins.<name> in the configuration.
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns The factory of the plugin, or an empty pointer (and the
    ///          error \a hpx::error::bad_plugin_type) if no plugin with this
    ///          name is loaded and enabled on this locality, or if its factory
    ///          isn't a \a Factory.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise it throws an instance of
    ///           hpx::exception.
    HPX_CXX_EXPORT template <typename Factory = plugins::plugin_factory_base>
    std::shared_ptr<Factory> get_plugin_factory(
        std::string const& name, error_code& ec = throws)
    {
        static_assert(std::is_base_of_v<plugins::plugin_factory_base, Factory>,
            "the factory type of a plugin derives from "
            "hpx::plugins::plugin_factory_base");

        // the lookup lives in the runtime; it has reported the error already
        // if there is no factory
        std::shared_ptr<plugins::plugin_factory_base> f =
            detail::get_plugin_factory(name, ec);

        if constexpr (std::is_same_v<Factory, plugins::plugin_factory_base>)
        {
            return f;
        }
        else
        {
            if (!f)
                return {};

            std::shared_ptr<Factory> typed =
                std::dynamic_pointer_cast<Factory>(HPX_MOVE(f));
            if (!typed)
            {
                HPX_THROWS_IF(ec, hpx::error::bad_plugin_type,
                    "hpx::get_plugin_factory",
                    "the factory of the plugin '{}' isn't of the requested "
                    "type",
                    name);
            }
            return typed;
        }
    }
}    // namespace hpx
