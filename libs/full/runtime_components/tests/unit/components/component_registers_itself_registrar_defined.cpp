//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Creating a component that registers itself compiles where its registrar is
// defined (see fail_compile_component_registers_itself_registrar_missing).

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/runtime_components.hpp>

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
