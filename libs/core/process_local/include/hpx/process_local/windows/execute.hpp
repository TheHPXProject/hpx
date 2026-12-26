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
#include <hpx/process_local/windows/executor.hpp>
// (process_handle, and the deprecated aliases that code including this
// header got before the rename)
#include <hpx/process_local/child.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <utility>
#endif

namespace hpx::process::windows {

    HPX_CXX_CORE_EXPORT template <typename... Ts>
    process_handle execute(Ts&&... ts)
    {
        return executor()(HPX_FORWARD(Ts, ts)...);
    }
}    // namespace hpx::process::windows

#endif
