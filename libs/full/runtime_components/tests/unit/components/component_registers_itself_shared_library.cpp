//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Components that register themselves, defined in a shared library (see
// component_registers_itself_library) and created both by the library and by
// the executable: both modules register them, and have to share their type
// ids, and the heap of the managed component.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include "component_registers_itself_library/shared_counter.hpp"

#include <cstdint>

int main()
{
    HPX_TEST_EQ(hpx::components::get_component_type<app::shared_counter>(),
        app::shared_counter_type());
    HPX_TEST_NEQ(app::shared_counter_type(),
        to_int(hpx::components::component_enum_type::invalid));
    HPX_TEST_EQ(static_cast<void const*>(&hpx::components::component_heap<
                    app::shared_managed_counter::wrapping_type>()),
        app::shared_managed_counter_heap());

    for (hpx::id_type const& locality : hpx::find_all_localities())
    {
        std::uint32_t const locality_id =
            hpx::naming::get_locality_id_from_id(locality);

        // created by the library, called by the executable
        hpx::id_type const from_library = app::create_shared_counter(locality);
        hpx::async<&app::shared_counter::add>(from_library, 20).get();
        HPX_TEST_EQ(
            hpx::async<&app::shared_counter::add>(from_library, 22).get(),
            std::int64_t(42));
        HPX_TEST_EQ(hpx::async<&app::shared_counter::where>(from_library).get(),
            locality_id);

        // created and called by the executable
        hpx::id_type const from_executable =
            hpx::new_<app::shared_counter>(locality).get();
        HPX_TEST_EQ(
            hpx::async<&app::shared_counter::add>(from_executable, 7).get(),
            std::int64_t(7));

        // instances of the managed component are allocated by the module
        // creating them, and freed when their last reference goes away, by
        // whichever module's registration the runtime uses
        for (int i = 0; i != 3; ++i)
        {
            hpx::id_type const managed_from_library =
                app::create_shared_managed_counter(locality);
            hpx::id_type const managed_from_executable =
                hpx::new_<app::shared_managed_counter>(locality).get();

            HPX_TEST_EQ(hpx::async<&app::shared_managed_counter::add>(
                            managed_from_library, 42)
                            .get(),
                std::int64_t(42));
            HPX_TEST_EQ(hpx::async<&app::shared_managed_counter::add>(
                            managed_from_executable, 42)
                            .get(),
                std::int64_t(42));
        }
    }

    return hpx::util::report_errors();
}
#endif
