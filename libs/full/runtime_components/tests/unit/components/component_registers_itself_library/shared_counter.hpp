//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A component that registers itself, defined in a shared library and used
// from the executable as well.

#pragma once

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>

#include <cstdint>

namespace app {

    // The component class is exported, so that the library and the
    // executable share its type id when building with hidden visibility.
    struct HPX_COMPONENT_EXPORT shared_counter
      : hpx::components::component_base<shared_counter>
    {
        using component_registers_itself = shared_counter;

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

    // Creates the component from inside the library.
    HPX_COMPONENT_EXPORT hpx::id_type create_shared_counter(
        hpx::id_type const& locality);

    // The component type as the library sees it.
    HPX_COMPONENT_EXPORT hpx::components::component_type shared_counter_type();
}    // namespace app
#endif
