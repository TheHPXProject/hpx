//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::get_plugin_factory gives the factory of any plugin loaded on this
// locality, so that an application can define kinds of plugins of its own
// (their factory base class derives from hpx::plugins::plugin_factory_base).
// This test checks that it hands out the factories of the plugins named in
// the configuration (the sections hpx.plugins.<name>), always the same one
// for the same name, and that it reports a plugin it doesn't know. The typed
// hpx::get_plugin_factory<Factory> casts the factory to the factory type of a
// kind of plugins, and reports a factory that is of another type.

#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/string_util.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/runtime_distributed.hpp>

#include <cstddef>
#include <iostream>
#include <memory>
#include <string>

namespace {

    // the factory base class of a kind of plugins no loaded plugin is of
    struct unknown_factory_base : hpx::plugins::plugin_factory_base
    {
        virtual int create() = 0;
    };

    // whether the section of a plugin leaves it enabled, as the runtime reads
    // it when it loads the plugins (see runtime_support::load_plugins)
    bool is_enabled(hpx::util::section const& sect)
    {
        if (!sect.has_entry("enabled"))
            return true;

        std::string value = sect.get_entry("enabled");
        hpx::string_util::to_lower(value);
        return value != "no" && value != "false" && value != "0";
    }

    void test_unknown_plugin()
    {
        std::string const name = "no_such_plugin_for_get_plugin_factory";

        // with an error code: no factory, and the error says why
        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST(!hpx::get_plugin_factory(name, ec));
        HPX_TEST(ec);
        HPX_TEST_EQ(hpx::get_error(ec), hpx::error::bad_plugin_type);

        // without one, it throws
        bool caught = false;
        try
        {
            [[maybe_unused]] auto const f = hpx::get_plugin_factory(name);
        }
        catch (hpx::exception const& e)
        {
            caught = true;
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_plugin_type);
        }
        HPX_TEST(caught);
    }

    // The plugins named in the configuration. A section may name a plugin
    // whose library couldn't be loaded, which then has no factory either: what
    // is checked is that a factory comes back for the others, and the same one
    // each time.
    void test_configured_plugins()
    {
        hpx::util::section const* plugins =
            hpx::get_runtime().get_config().get_section("hpx.plugins");
        if (plugins == nullptr)
        {
            std::cout << "no plugins configured" << std::endl;
            return;
        }

        std::size_t found = 0;
        for (auto const& [name, sect] : plugins->get_sections())
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            std::shared_ptr<hpx::plugins::plugin_factory_base> const f =
                hpx::get_plugin_factory(name, ec);

            if (!is_enabled(sect))
            {
                // a disabled plugin has no factory to hand out
                HPX_TEST(!f);
                HPX_TEST_EQ(hpx::get_error(ec), hpx::error::bad_plugin_type);
                continue;
            }

            if (ec)
            {
                std::cout << "plugin " << name << ": not loaded" << std::endl;
                HPX_TEST(!f);
                continue;
            }

            HPX_TEST(f != nullptr);
            HPX_TEST(hpx::get_plugin_factory(name) == f);

            // typed: the base class itself gives the same factory, a factory
            // type it isn't of an error
            HPX_TEST(hpx::get_plugin_factory<hpx::plugins::plugin_factory_base>(
                         name) == f);

            hpx::error_code typed_ec(hpx::throwmode::lightweight);
            HPX_TEST(
                !hpx::get_plugin_factory<unknown_factory_base>(name, typed_ec));
            HPX_TEST_EQ(hpx::get_error(typed_ec), hpx::error::bad_plugin_type);

            bool caught = false;
            try
            {
                [[maybe_unused]] auto const typed =
                    hpx::get_plugin_factory<unknown_factory_base>(name);
            }
            catch (hpx::exception const& e)
            {
                caught = true;
                HPX_TEST_EQ(e.get_error(), hpx::error::bad_plugin_type);
            }
            HPX_TEST(caught);

            ++found;
        }

        std::cout << found << " plugins found" << std::endl;
        HPX_TEST_LT(std::size_t(0), found);
    }
}    // namespace

int hpx_main(int, char**)
{
    test_unknown_plugin();
    test_configured_plugins();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
