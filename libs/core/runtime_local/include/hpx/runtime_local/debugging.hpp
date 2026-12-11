//  Copyright (c) 2007-2025 Hartmut Kaiser
//  Copyright (c) 2017      Denis Blank
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif

namespace hpx::util {

    /// Attaches a debugger if \c category is equal to the configuration entry
    /// hpx.attach-debugger.
    HPX_CXX_CORE_EXPORT void HPX_CORE_EXPORT may_attach_debugger(
        std::string const& category);
}    // namespace hpx::util
