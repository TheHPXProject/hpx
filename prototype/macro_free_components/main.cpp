//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A component with no HPX_REGISTER_COMPONENT and no action macros, created
// and called on every locality.

#include <hpx/hpx_main.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include "macro_free_component.hpp"

#include <cstdint>
#include <iostream>

struct counter : macro_free::component_base<counter>
{
    std::int64_t add(std::int64_t const n)
    {
        value += n;
        return value;
    }

    std::uint32_t where() const
    {
        return hpx::get_locality_id();
    }

    std::int64_t value = 0;
};

// A second component, to check that two components get distinct names and
// component types.
struct greeter : macro_free::component_base<greeter>
{
    std::uint32_t where() const
    {
        return hpx::get_locality_id();
    }
};

int main()
{
    auto const localities = hpx::find_all_localities();
    std::cout << "localities: " << localities.size() << "\n";

    for (hpx::id_type const& locality : localities)
    {
        hpx::id_type const c = hpx::new_<counter>(locality).get();

        hpx::async<&counter::add>(c, 20).get();
        std::int64_t const result = hpx::async<&counter::add>(c, 22).get();
        HPX_TEST_EQ(result, std::int64_t(42));

        std::uint32_t const counter_on = hpx::async<&counter::where>(c).get();
        HPX_TEST_EQ(counter_on, hpx::naming::get_locality_id_from_id(locality));

        hpx::id_type const g = hpx::new_<greeter>(locality).get();
        std::uint32_t const greeter_on = hpx::async<&greeter::where>(g).get();
        HPX_TEST_EQ(greeter_on, counter_on);

        std::cout << "counter on locality " << counter_on << " returned "
                  << result << ", greeter on locality " << greeter_on << "\n";
    }

    HPX_TEST_NEQ(hpx::components::get_component_type<counter>(),
        hpx::components::get_component_type<greeter>());
    std::cout << "component types: counter "
              << hpx::components::get_component_type<counter>() << ", greeter "
              << hpx::components::get_component_type<greeter>() << "\n";

    return hpx::util::report_errors();
}
