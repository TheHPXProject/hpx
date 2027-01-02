//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/external_test/macros.hpp>
#include <hpx/modules/futures.hpp>

#include <external_test_library.h>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif

namespace hpx::external_test {

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT hpx::future<int> answer();

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT external_test_library_value
    library_value();

    HPX_CXX_CORE_EXPORT inline std::string question()
    {
        return "unknown";
    }
}    // namespace hpx::external_test
