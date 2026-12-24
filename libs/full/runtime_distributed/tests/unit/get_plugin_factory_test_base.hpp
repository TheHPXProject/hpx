//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The factory base class of a kind of plugins that only the test
// get_plugin_factory knows, as an application would define one. It lives in a
// library of its own, which both the test and the plugin library
// (get_plugin_factory_test_plugin.cpp) link: the plugin library can be
// unloaded then, and the type information of this class is the same in both,
// so that hpx::get_plugin_factory can cast a factory to it.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/plugin_factories.hpp>

#if defined(HPX_GET_PLUGIN_FACTORY_TEST_BASE_EXPORTS)
#define HPX_GET_PLUGIN_FACTORY_TEST_BASE_EXPORT HPX_SYMBOL_EXPORT
#else
#define HPX_GET_PLUGIN_FACTORY_TEST_BASE_EXPORT HPX_SYMBOL_IMPORT
#endif

namespace test {

    struct HPX_GET_PLUGIN_FACTORY_TEST_BASE_EXPORT test_factory_base
      : hpx::plugins::plugin_factory_base
    {
        // defined in get_plugin_factory_test_base.cpp, so that the type
        // information is emitted there, once
        ~test_factory_base() override;

        // what a factory of this kind does: here, it tells which plugin it is
        [[nodiscard]] virtual int id() const = 0;
    };
}    // namespace test
