//  Copyright (c) 2023-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file execution_policy_scheduling_property.hpp

#pragma once

#include <hpx/modules/async_base.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::execution::experimental {

    // Scheduling property implementations for execution policies are provided
    // through the public query() member functions on execution_policy (see
    // hpx/executors/execution_policy.hpp). The scheduling property CPOs detect
    // those members directly (via property_base), so no tag_invoke bridge is
    // needed here.
}    // namespace hpx::execution::experimental
