//  Copyright (c) 2026 Apoorv Shah
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/supervision.hpp>

#include "common_action.hpp"

int main(int argc, char* argv[])
{
    [[maybe_unused]] auto const type =
        hpx::supervision::registry::get_component_type();
    return hpx::init(nullptr, argc, argv);
}

#endif
