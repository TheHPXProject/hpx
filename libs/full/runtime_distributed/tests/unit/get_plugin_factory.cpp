//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::get_plugin_factory gives the factory of any plugin loaded on this
// locality, so that an application can define kinds of plugins of its own
// (their factory base class derives from hpx::plugins::plugin_factory_base).
//
// The plugin library get_plugin_factory_test_plugin has two plugins of the
// kind test::test_factory_base (get_plugin_factory_test_base.hpp), which lives
// in a library of its own, as it would in an application: one enabled, one
// disabled by its section. This test checks that the enabled one is found and
// can be cast to that kind, that the disabled one and unknown names are
// reported, that a factory isn't cast to a kind it isn't of, and that a
// factory kept after the runtime has stopped can still be used and released.

#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include "get_plugin_factory_test_base.hpp"

#include <memory>
#include <string>

namespace {

    std::string const enabled = "get_plugin_factory_test_enabled";
    std::string const disabled = "get_plugin_factory_test_disabled";

    // the factory base class of a kind of plugins no loaded plugin is of
    struct unknown_factory_base : hpx::plugins::plugin_factory_base
    {
        virtual int create() = 0;
    };

    // a factory kept after the runtime has stopped, see main()
    std::shared_ptr<test::test_factory_base> kept;

    // checks that looking up the plugin with this name fails, with an error
    // code and with an exception
    template <typename Factory>
    void test_not_found(std::string const& name)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST(!hpx::get_plugin_factory<Factory>(name, ec));
        HPX_TEST_EQ(hpx::get_error(ec), hpx::error::bad_plugin_type);

        bool caught = false;
        try
        {
            [[maybe_unused]] auto const f =
                hpx::get_plugin_factory<Factory>(name);
        }
        catch (hpx::exception const& e)
        {
            caught = true;
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_plugin_type);
        }
        HPX_TEST(caught);
    }

    void test_enabled()
    {
        // of the kind of the test, and the right plugin of it
        hpx::error_code ec(hpx::throwmode::lightweight);
        std::shared_ptr<test::test_factory_base> const f =
            hpx::get_plugin_factory<test::test_factory_base>(enabled, ec);
        HPX_TEST(!ec);
        HPX_TEST(f != nullptr);
        if (f == nullptr)
            return;
        HPX_TEST_EQ(f->id(), 1);

        // untyped, and again: the same factory
        HPX_TEST(hpx::get_plugin_factory(enabled).get() == f.get());
        HPX_TEST(
            hpx::get_plugin_factory<test::test_factory_base>(enabled).get() ==
            f.get());

        // it was loaded from a library, which it keeps loaded
        HPX_TEST(f->get_module() != nullptr);

        kept = f;
    }
}    // namespace

int hpx_main(int, char**)
{
    test_enabled();

    // disabled by its section
    test_not_found<test::test_factory_base>(disabled);
    test_not_found<hpx::plugins::plugin_factory_base>(disabled);

    // of another kind than the one asked for
    test_not_found<unknown_factory_base>(enabled);

    // no such plugin
    test_not_found<hpx::plugins::plugin_factory_base>(
        "no_such_plugin_for_get_plugin_factory");

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(hpx_main, argc, argv), 0);

    // The runtime has stopped and released its factories: the one kept here
    // keeps its library loaded, so it can still be used. Releasing it drops
    // the last reference to the library, which must not happen inside the
    // factory's own destructor (see plugin_factory_base::get_module).
    HPX_TEST(kept != nullptr);
    if (kept != nullptr)
    {
        HPX_TEST_EQ(kept->id(), 1);
        kept.reset();
    }

    return hpx::util::report_errors();
}
