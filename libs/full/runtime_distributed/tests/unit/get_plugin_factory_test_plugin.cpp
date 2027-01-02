//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Two plugins of the kind test::test_factory_base, for the test
// get_plugin_factory: one enabled, and one whose section disables it.

#include <hpx/config.hpp>
#include <hpx/modules/plugin_factories.hpp>

#include "get_plugin_factory_test_base.hpp"

namespace test {

    template <int Id>
    struct test_factory : test_factory_base
    {
        // the arguments the runtime creates every plugin factory with
        test_factory(
            hpx::util::section const*, hpx::util::section const*, bool) noexcept
        {
        }

        [[nodiscard]] int id() const override
        {
            return Id;
        }
    };

    using enabled_factory = test_factory<1>;
    using disabled_factory = test_factory<2>;
}    // namespace test

// The second one is disabled by its own section: this line comes after the
// "enabled = 1" the registry writes, and replaces it.
template <>
struct hpx::traits::plugin_config_data<test::disabled_factory>
{
    static constexpr char const* call() noexcept
    {
        return "enabled = 0";
    }
};

HPX_REGISTER_PLUGIN_MODULE_DYNAMIC()

HPX_REGISTER_PLUGIN_FACTORY_BASE(
    test::enabled_factory, get_plugin_factory_test_enabled)
HPX_DEF_UNIQUE_PLUGIN_NAME(
    test::enabled_factory, get_plugin_factory_test_enabled)
HPX_REGISTER_PLUGIN_REGISTRY_2(
    test::enabled_factory, get_plugin_factory_test_enabled)

HPX_REGISTER_PLUGIN_FACTORY_BASE(
    test::disabled_factory, get_plugin_factory_test_disabled)
HPX_DEF_UNIQUE_PLUGIN_NAME(
    test::disabled_factory, get_plugin_factory_test_disabled)
HPX_REGISTER_PLUGIN_REGISTRY_2(
    test::disabled_factory, get_plugin_factory_test_disabled)
