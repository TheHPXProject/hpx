//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

namespace hpx::parcelset::policies::external_test {

    // The number of parcelports that the runtime has created
    HPX_CXX_EXPORT HPX_EXPORT int created_parcelports() noexcept;
}    // namespace hpx::parcelset::policies::external_test
