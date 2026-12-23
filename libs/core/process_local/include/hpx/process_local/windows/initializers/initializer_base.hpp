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

        // after on_CreateProcess_setup of all initializers
        template <typename WindowsExecutor>
        constexpr void on_CreateProcess_prepare(WindowsExecutor&) const noexcept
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

        // Once the launch has failed: an initializer's hook threw
        // (on_CreateProcess_setup, on_CreateProcess_error or
        // on_CreateProcess_success, the child is ended then), or
        // CreateProcess failed. It is called for every initializer, also for
        // one whose on_CreateProcess_setup wasn't called, after all other
        // hooks, before an exception reaches the caller. An initializer
        // releases here what it holds for the launch (it may be used for
        // another one). It must not throw.
        template <typename WindowsExecutor>
        constexpr void on_launch_error(WindowsExecutor&) const noexcept
        {
        }
    };
}    // namespace hpx::process::windows::initializers

#endif
