//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Creating a component that registers itself where its registrar isn't
// defined must fail to compile, instead of failing at runtime because the
// component was never registered.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/components_base.hpp>

struct counter : hpx::components::component_base<counter>
{
    using component_registers_itself = counter;
};

void create_counter()
{
    hpx::components::server::create<hpx::components::component<counter>>();
}
#endif

int main()
{
    return 0;
}
