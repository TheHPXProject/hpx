//  Copyright Vladimir Prus 2004.
//  Copyright (c) 2005-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/plugin/config.hpp>
#include <hpx/plugin/virtual_constructor.hpp>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::util::plugin {

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        HPX_CXX_CORE_EXPORT struct HPX_PLUGIN_EXPORT_API dll_handle_holder
        {
            explicit dll_handle_holder(dll_handle dll) noexcept
              : m_dll(HPX_MOVE(dll))
            {
            }

            ~dll_handle_holder() = default;

            // The handle of the library the object was created by, which the
            // object keeps loaded
            [[nodiscard]] dll_handle const& get_dll_handle() const noexcept
            {
                return m_dll;
            }

        private:
            dll_handle m_dll;
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Wrapped, typename... Parameters>
    struct HPX_PLUGIN_EXPORT_API plugin_wrapper
      : public detail::dll_handle_holder
      , public Wrapped
    {
        explicit plugin_wrapper(dll_handle dll, Parameters... parameters)
          : detail::dll_handle_holder(HPX_MOVE(dll))
          , Wrapped(HPX_MOVE(parameters)...)
        {
        }
    };
}    // namespace hpx::util::plugin

#include <hpx/config/warnings_suffix.hpp>
