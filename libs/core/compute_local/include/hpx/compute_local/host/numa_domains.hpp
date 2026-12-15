///////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <hpx/config.hpp>
#include <hpx/compute_local/host/target.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <vector>
#endif

namespace hpx::compute::host {

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<target> numa_domains();
}    // namespace hpx::compute::host
