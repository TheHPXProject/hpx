//  Copyright (c) 2019 Mikael Simberg
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/config/thread_name.hpp>

#include <string>

namespace hpx::detail {

    // Not inlined, and with a fence: a task that was suspended can
    // continue on another worker, and has to use that one's (see #6540)
    HPX_NOINLINE std::string& thread_name()
    {
        HPX_COMPILER_FENCE;
        thread_local std::string thread_name_;
        return thread_name_;
    }
}    // namespace hpx::detail
