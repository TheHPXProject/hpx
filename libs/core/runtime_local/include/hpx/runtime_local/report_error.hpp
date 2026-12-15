//  Copyright (c) 2016 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/runtime_local/report_error.hpp

#pragma once

#include <hpx/config.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#endif

namespace hpx {

    /// The function report_error reports the given exception to the console
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void report_error(
        std::size_t num_thread, std::exception_ptr const& e);

    /// The function report_error reports the given exception to the console
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void report_error(
        std::exception_ptr const& e);
}    // namespace hpx
