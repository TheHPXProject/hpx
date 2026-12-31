//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// The specializations of the policy traits (policy_elements_per_call,
// policy_kind_of, element_wise_policy, is_projected_callable) for the policies
// that need them. The headers that define the traits include this one, as the
// specializations have to be visible wherever the traits are used.

#include <hpx/config.hpp>
#include <hpx/parallel/unseq/elements_per_call.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/parallel/datapar/elements_per_call.hpp>
#include <hpx/parallel/datapar/policy_kind.hpp>
#include <hpx/parallel/datapar/projected.hpp>
#endif
