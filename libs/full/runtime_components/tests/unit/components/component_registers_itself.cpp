//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Components that register themselves (hpx::traits::component_registers_itself)
// need no HPX_REGISTER_COMPONENT. Together with hpx::async<&f>, they need no
// macros at all.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace app {

    // opts in with a member type alias, and gets a name generated from its
    // type
    struct counter : hpx::components::component_base<counter>
    {
        using component_registers_itself = counter;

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

    // opts in by specializing the trait (below), and names itself, with
    // upper case letters, which the plugin lists don't keep
    struct greeter : hpx::components::component_base<greeter>
    {
        static constexpr char const* component_name = "App_Greeter";

        std::uint32_t where() const
        {
            return hpx::get_locality_id();
        }
    };

    // a managed component
    struct managed_counter
      : hpx::components::managed_component_base<managed_counter>
    {
        using component_registers_itself = managed_counter;

        std::int64_t add(std::int64_t const n)
        {
            value += n;
            return value;
        }

        std::int64_t value = 0;
    };

    // derived from a component that registers itself, without opting in
    struct derived_counter : counter
    {
    };
}    // namespace app

template <>
struct hpx::traits::component_registers_itself<app::greeter> : std::true_type
{
};

static_assert(hpx::traits::component_registers_itself_v<app::counter>);
static_assert(hpx::traits::component_registers_itself_v<app::greeter>);
static_assert(hpx::traits::component_registers_itself_v<app::managed_counter>);
static_assert(!hpx::traits::component_registers_itself_v<app::derived_counter>);

///////////////////////////////////////////////////////////////////////////////
void test_names()
{
    using hpx::components::get_component_module_name;
    using hpx::components::get_component_name;

    // a generated name is made of lower case letters, digits and the
    // underscores that start the encoded characters
    std::string const counter_name = get_component_name<app::counter>();
    HPX_TEST(counter_name.find("counter") != std::string::npos);
    HPX_TEST(std::ranges::all_of(counter_name, [](char const c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    }));

    HPX_TEST_EQ(std::string(get_component_name<app::greeter>()),
        std::string("App_Greeter"));
    HPX_TEST_NEQ(std::string(get_component_name<app::counter>()),
        std::string(get_component_name<app::managed_counter>()));

    HPX_TEST_EQ(std::string(get_component_module_name<
                    hpx::components::component<app::counter>>()),
        std::string("hpx"));
}

void test_components(hpx::id_type const& locality)
{
    std::uint32_t const locality_id =
        hpx::naming::get_locality_id_from_id(locality);

    hpx::id_type const c = hpx::new_<app::counter>(locality).get();
    hpx::async<&app::counter::add>(c, 20).get();
    HPX_TEST_EQ(hpx::async<&app::counter::add>(c, 22).get(), std::int64_t(42));
    HPX_TEST_EQ(hpx::async<&app::counter::where>(c).get(), locality_id);

    hpx::id_type const g = hpx::new_<app::greeter>(locality).get();
    HPX_TEST_EQ(hpx::async<&app::greeter::where>(g).get(), locality_id);

    hpx::id_type const m = hpx::new_<app::managed_counter>(locality).get();
    hpx::async<&app::managed_counter::add>(m, 40).get();
    HPX_TEST_EQ(
        hpx::async<&app::managed_counter::add>(m, 2).get(), std::int64_t(42));
}

// binpacking looks the component up by its name
void test_binpacking()
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    std::size_t const count = 2 * localities.size();

    std::vector<hpx::id_type> const counters =
        hpx::new_<app::counter[]>(hpx::binpacked(localities), count).get();
    HPX_TEST_EQ(counters.size(), count);

    for (hpx::id_type const& c : counters)
    {
        HPX_TEST_EQ(
            hpx::async<&app::counter::add>(c, 42).get(), std::int64_t(42));
    }
}

void test_component_types()
{
    using hpx::components::component_type;
    using hpx::components::get_component_type;

    component_type const invalid =
        to_int(hpx::components::component_enum_type::invalid);
    component_type const counter_type = get_component_type<app::counter>();
    component_type const greeter_type = get_component_type<app::greeter>();
    component_type const managed_type =
        get_component_type<app::managed_counter>();

    HPX_TEST_NEQ(counter_type, invalid);
    HPX_TEST_NEQ(greeter_type, invalid);
    HPX_TEST_NEQ(managed_type, invalid);
    HPX_TEST_NEQ(counter_type, greeter_type);
    HPX_TEST_NEQ(counter_type, managed_type);
    HPX_TEST_NEQ(greeter_type, managed_type);
}

int main()
{
    test_names();

    for (hpx::id_type const& locality : hpx::find_all_localities())
    {
        test_components(locality);
    }

    test_binpacking();
    test_component_types();

    return hpx::util::report_errors();
}
#endif
