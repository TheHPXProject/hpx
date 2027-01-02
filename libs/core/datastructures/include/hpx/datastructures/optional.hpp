//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>    // for std::hash<std::optional<T>>
#include <optional>
#endif

// hpx::optional used to have its own implementation for compilers whose
// std::optional didn't support guaranteed copy elision in emplace. All
// supported compilers do now, so these are kept only for existing code.
namespace hpx {

    HPX_CXX_CORE_EXPORT using std::bad_optional_access;
    HPX_CXX_CORE_EXPORT using std::make_optional;
    HPX_CXX_CORE_EXPORT using std::nullopt;
    HPX_CXX_CORE_EXPORT using std::nullopt_t;
    HPX_CXX_CORE_EXPORT using std::optional;
}    // namespace hpx
