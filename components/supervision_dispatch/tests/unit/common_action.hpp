//  Copyright (c) 2026 Apoorv Shah
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/hpx.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/supervision_dispatch.hpp>

#include <iostream>

inline int my_func()
{
    std::cout << "my_func executed on locality " << hpx::get_locality_id()
              << std::endl;
    return 42;
}

HPX_DEFINE_PLAIN_ACTION(my_func, my_action);
HPX_REGISTER_ACTION_AND_FENCED_DECLARATION(my_action)
HPX_REGISTER_ACTION_AND_FENCED(my_action)
