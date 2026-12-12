//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Uses shared_counter, which lives in a shared library, from the executable
// as well: both modules instantiate the registration code.

#include <hpx/hpx_main.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include "shared_counter.hpp"

#include <cstdint>
#include <iostream>

int main()
{
    std::cout << "component type seen by executable: "
              << hpx::components::get_component_type<shared_counter>()
              << ", by library: " << type_in_library() << "\n";
    HPX_TEST_EQ(hpx::components::get_component_type<shared_counter>(),
        type_in_library());

    for (hpx::id_type const& locality : hpx::find_all_localities())
    {
        // created by the library, called by the executable
        hpx::id_type const from_library = create_in_library(locality);
        hpx::async<&shared_counter::add>(from_library, 20).get();
        HPX_TEST_EQ(hpx::async<&shared_counter::add>(from_library, 22).get(),
            std::int64_t(42));

        // created and called by the executable
        hpx::id_type const from_executable =
            hpx::new_<shared_counter>(locality).get();
        HPX_TEST_EQ(hpx::async<&shared_counter::add>(from_executable, 7).get(),
            std::int64_t(7));

        std::cout << "locality "
                  << hpx::async<&shared_counter::where>(from_library).get()
                  << ": both instances work\n";
    }

    return hpx::util::report_errors();
}
