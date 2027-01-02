//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A component that registers itself must not be registered with
// HPX_REGISTER_COMPONENT as well.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/components.hpp>

struct counter : hpx::components::component_base<counter>
{
    using component_registers_itself = counter;
};

using counter_type = hpx::components::component<counter>;
HPX_REGISTER_COMPONENT(counter_type, counter)
#endif

int main()
{
    return 0;
}
