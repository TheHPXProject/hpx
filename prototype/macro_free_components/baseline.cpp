//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Baseline: what plain HPX does with a component that isn't registered with
// HPX_REGISTER_COMPONENT.
//
// With no macro at all this file doesn't link: component_heap_helper and
// component_type_database::get have no definitions. Build with
// -DBASELINE_NO_MACROS to see that.
//
// By default it adds only the two macros that fix the link errors. It then
// links, but hpx::new_ fails on every locality, because nothing registers
// the component factory and registry with the runtime. The test passes when
// it sees that failure.

#include <hpx/hpx_main.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <iostream>

struct plain_counter : hpx::components::component_base<plain_counter>
{
    int add(int n)
    {
        return value += n;
    }

    int value = 0;
};

#if !defined(BASELINE_NO_MACROS)
HPX_REGISTER_COMPONENT_HEAP(hpx::components::component<plain_counter>)
HPX_DEFINE_GET_COMPONENT_TYPE(plain_counter)
#endif

int main()
{
    for (hpx::id_type const& locality : hpx::find_all_localities())
    {
        bool failed = false;
        try
        {
            hpx::id_type c = hpx::new_<plain_counter>(locality).get();
            hpx::async<&plain_counter::add>(c, 42).get();
        }
        catch (hpx::exception const& e)
        {
            std::cout << "locality "
                      << hpx::naming::get_locality_id_from_id(locality) << ": "
                      << e.what() << "\n";
            failed = e.get_error() == hpx::error::bad_request;
        }
        HPX_TEST(failed);
    }
    return hpx::util::report_errors();
}
