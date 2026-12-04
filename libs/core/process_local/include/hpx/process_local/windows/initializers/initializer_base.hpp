// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)

namespace hpx::process::windows::initializers {

    HPX_CXX_CORE_EXPORT struct initializer_base
    {
        template <typename WindowsExecutor>
        constexpr void on_CreateProcess_setup(WindowsExecutor&) const noexcept
        {
        }

        template <typename WindowsExecutor>
        constexpr void on_CreateProcess_error(WindowsExecutor&) const noexcept
        {
        }

        template <typename WindowsExecutor>
        constexpr void on_CreateProcess_success(WindowsExecutor&) const noexcept
        {
        }
    };

    namespace detail {

        // whether an initializer has set a standard handle of the startup
        // info (the executor starts them as INVALID_HANDLE_VALUE)
        inline bool is_unset(HANDLE h) noexcept
        {
            return h == nullptr || h == INVALID_HANDLE_VALUE;
        }

        // a standard handle of this process, made inheritable (a child gets
        // only inheritable handles; this process's standard handles may not
        // be, for instance a file it opened itself)
        inline HANDLE inheritable_std_handle(DWORD which) noexcept
        {
            HANDLE const h = ::GetStdHandle(which);
            if (!is_unset(h))
                ::SetHandleInformation(
                    h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
            return h;
        }

        // With STARTF_USESTDHANDLES the child gets all three standard handles
        // of the startup info: the ones no initializer set are those of this
        // process.
        template <typename StartupInfo>
        void use_std_handles(StartupInfo& info)
        {
            if (is_unset(info.hStdInput))
                info.hStdInput = inheritable_std_handle(STD_INPUT_HANDLE);
            if (is_unset(info.hStdOutput))
                info.hStdOutput = inheritable_std_handle(STD_OUTPUT_HANDLE);
            if (is_unset(info.hStdError))
                info.hStdError = inheritable_std_handle(STD_ERROR_HANDLE);
            info.dwFlags |= STARTF_USESTDHANDLES;
        }
    }    // namespace detail
}    // namespace hpx::process::windows::initializers

#endif
