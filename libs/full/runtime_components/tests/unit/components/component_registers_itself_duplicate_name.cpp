//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Two different component types that register themselves under the same name
// make the runtime fail to start, instead of one of them being dropped. The
// plugin lists ignore letter case, so names that differ in case only are the
// same name.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

namespace first {

    struct counter : hpx::components::component_base<counter>
    {
        using component_registers_itself = counter;
        static constexpr char const* component_name = "duplicate_counter";
    };
}    // namespace first

namespace second {

    struct counter : hpx::components::component_base<counter>
    {
        using component_registers_itself = counter;
        static constexpr char const* component_name = "Duplicate_Counter";
    };
}    // namespace second

int hpx_main()
{
    // creating the components instantiates their registrars
    hpx::new_<first::counter>(hpx::find_here()).get();
    hpx::new_<second::counter>(hpx::find_here()).get();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    bool caught = false;
    try
    {
        hpx::init(argc, argv);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::duplicate_component_id;
    }
    HPX_TEST(caught);

    return hpx::util::report_errors();
}
#endif
