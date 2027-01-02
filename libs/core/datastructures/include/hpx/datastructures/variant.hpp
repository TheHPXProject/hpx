//  Copyright (c) 2021-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <variant>
#endif

// hpx::variant used to have its own implementation for compilers that didn't
// support guaranteed copy elision. All supported compilers do now, so these are
// kept only for existing code.
namespace hpx {

    HPX_CXX_CORE_EXPORT using std::get;
    HPX_CXX_CORE_EXPORT using std::holds_alternative;
    HPX_CXX_CORE_EXPORT using std::monostate;
    HPX_CXX_CORE_EXPORT using std::variant;
    HPX_CXX_CORE_EXPORT using std::visit;
}    // namespace hpx
