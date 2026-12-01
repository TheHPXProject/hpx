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

        // With STARTF_USESTDHANDLES the child gets all three standard handles
        // of the startup info: the ones no bind_std* initializer set are
        // those of this process.
        template <typename StartupInfo>
        void use_std_handles(StartupInfo& info)
        {
            if (info.hStdInput == nullptr)
                info.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
            if (info.hStdOutput == nullptr)
                info.hStdOutput = ::GetStdHandle(STD_OUTPUT_HANDLE);
            if (info.hStdError == nullptr)
                info.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);
            info.dwFlags |= STARTF_USESTDHANDLES;
        }
    }    // namespace detail
}    // namespace hpx::process::windows::initializers

#endif
