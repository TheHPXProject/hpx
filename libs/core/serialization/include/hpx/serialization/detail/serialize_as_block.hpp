//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/basic_archive.hpp>
#include <hpx/serialization/input_archive.hpp>
#include <hpx/serialization/output_archive.hpp>

#include <cstddef>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::serialization::detail {

    // Writes the values as one block of their bytes, with one type tag,
    // instead of one by one, where the archive allows bitwise copies (as it
    // does for a bitwise serializable type). Otherwise (another endianness,
    // array optimization turned off) it writes them one by one. The other
    // end has to read the same types in the same order.
    HPX_CXX_CORE_EXPORT template <typename... Ts>
    void serialize_as_block(output_archive& ar, Ts const&... ts)
    {
        static_assert((std::is_trivially_copyable_v<Ts> && ...),
            "only trivially copyable values can be written as bytes");

        if (ar.disable_array_optimization() || ar.endianess_differs())
        {
            (ar << ... << ts);
            return;
        }

        std::byte data[(sizeof(Ts) + ...)];
        std::byte* p = data;
        ((std::memcpy(p, &ts, sizeof(Ts)), p += sizeof(Ts)), ...);
        ar.save_binary(
            array_of_fundamental_type_v<std::byte>, data, sizeof(data));
    }

    // Reads values written by serialize_as_block
    HPX_CXX_CORE_EXPORT template <typename... Ts>
    void serialize_as_block(input_archive& ar, Ts&... ts)
    {
        static_assert((std::is_trivially_copyable_v<Ts> && ...),
            "only trivially copyable values can be read as bytes");

        if (ar.disable_array_optimization() || ar.endianess_differs())
        {
            (ar >> ... >> ts);
            return;
        }

        std::byte data[(sizeof(Ts) + ...)];
        ar.load_binary(
            array_of_fundamental_type_v<std::byte>, data, sizeof(data));
        std::byte const* p = data;
        ((std::memcpy(&ts, p, sizeof(Ts)), p += sizeof(Ts)), ...);
    }
}    // namespace hpx::serialization::detail
