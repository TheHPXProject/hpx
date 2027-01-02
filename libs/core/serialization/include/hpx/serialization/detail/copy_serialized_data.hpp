//  Copyright (c) 2017-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace hpx::serialization::detail {

    // Copies the bytes of a serialized value: the common sizes are copied
    // with a fixed size, which is faster than a call to memcpy with a size
    // known only at run time.
    HPX_CXX_CORE_EXPORT constexpr void copy_serialized_data(
        void* dest, void const* address, std::size_t const count) noexcept
    {
        switch (count)
        {
        case 16:
            std::memcpy(dest, address, 16);
            break;

        case 8:
            std::memcpy(dest, address, 8);
            break;

        case 4:
            std::memcpy(dest, address, 4);    // -V112
            break;

        case 2:
            std::memcpy(dest, address, 2);
            break;

        case 1:
            *static_cast<std::uint8_t*>(dest) =
                *static_cast<std::uint8_t const*>(address);
            break;

        default:
            std::memcpy(dest, address, count);
            break;
        }
    }
}    // namespace hpx::serialization::detail
