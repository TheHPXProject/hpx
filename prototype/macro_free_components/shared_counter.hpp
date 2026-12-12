//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A macro-free component defined in a shared library and used from both the
// library and the executable.

#pragma once

#include <hpx/config.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>

#include "macro_free_component.hpp"

#include <cstdint>

// HPX_SYMBOL_EXPORT is empty when HPX itself is built without hidden
// visibility, so the test exports its own two functions explicitly.
#define SHARED_COUNTER_EXPORT __attribute__((visibility("default")))

// USE_REGISTRATION_MACRO builds the same test with HPX_REGISTER_COMPONENT, as
// a control.
//
// A component used across a shared library boundary is exported, as HPX's
// own components are (HPX_COMPONENT_EXPORT). With -fvisibility=hidden, a
// template instantiated for a hidden type is hidden too, whatever the
// template's own visibility, so the macro-free registration needs it.
#if defined(USE_REGISTRATION_MACRO)
struct SHARED_COUNTER_EXPORT shared_counter
  : hpx::components::component_base<shared_counter>
#else
struct SHARED_COUNTER_EXPORT shared_counter
  : macro_free::component_base<shared_counter>
#endif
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

// Creates the component from inside the shared library.
SHARED_COUNTER_EXPORT hpx::id_type create_in_library(
    hpx::id_type const& locality);

// The component type as the shared library sees it.
SHARED_COUNTER_EXPORT hpx::components::component_type type_in_library();
