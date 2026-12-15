//  Copyright (c) 2022 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
#pragma once
#include <hpx/config.hpp>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#endif
namespace hpx {
    HPX_CXX_CORE_EXPORT using std::construct_at;
}    // namespace hpx
