//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/basic_archive.hpp>
// both archives through serialize.hpp, as the other serialization headers do:
// with reflection, input_archive.hpp included first reaches serialize.hpp
// (through access.hpp) before input_archive is complete
#include <hpx/serialization/serialize.hpp>

#include <cstddef>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::serialization::detail {

    // Puts the bytes of one value into the archive's byte order, or back:
    // reverses them if the archive's byte order isn't the one of this
    // machine. The same operation in both directions.
    HPX_CXX_CORE_EXPORT template <typename Archive>
    HPX_FORCEINLINE void to_archive_byte_order(
        [[maybe_unused]] Archive const& ar, [[maybe_unused]] std::byte* p,
        [[maybe_unused]] std::size_t size) noexcept
    {
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
        if (HPX_UNLIKELY(ar.endianess_differs()))
        {
            reverse_bytes(size, reinterpret_cast<char*>(p));
        }
#endif
    }

    // Writes the values as one block of their bytes, with one type tag,
    // instead of one by one. Within the block each value is in the archive's
    // byte order, as the archive writes single values. Both ends decide the
    // same way between the block and the values one by one: only from the
    // archive's flags (array optimization turned off), not from the byte
    // order of their machines, which may differ. The other end has to read
    // the same types in the same order.
    //
    // Only scalars (integers, enumerations, ...): a value's bytes are
    // reversed as a whole when the byte orders differ, which is right for a
    // scalar, not for a struct of several members.
    HPX_CXX_CORE_EXPORT template <typename... Ts>
    void serialize_as_block(output_archive& ar, Ts const&... ts)
    {
        static_assert((std::is_scalar_v<Ts> && ...),
            "only scalar values can be written as bytes in the archive's "
            "byte order");

        if (ar.disable_array_optimization())
        {
            (ar << ... << ts);
            return;
        }

        std::byte data[(sizeof(Ts) + ...)];
        std::byte* p = data;
        ((std::memcpy(p, &ts, sizeof(Ts)),
             to_archive_byte_order(ar, p, sizeof(Ts)), p += sizeof(Ts)),
            ...);
        ar.save_binary(
            array_of_fundamental_type_v<std::byte>, data, sizeof(data));
    }

    // Reads values written by serialize_as_block
    HPX_CXX_CORE_EXPORT template <typename... Ts>
    void serialize_as_block(input_archive& ar, Ts&... ts)
    {
        static_assert((std::is_scalar_v<Ts> && ...),
            "only scalar values can be read as bytes in the archive's byte "
            "order");

        if (ar.disable_array_optimization())
        {
            (ar >> ... >> ts);
            return;
        }

        std::byte data[(sizeof(Ts) + ...)];
        ar.load_binary(
            array_of_fundamental_type_v<std::byte>, data, sizeof(data));
        std::byte* p = data;
        ((to_archive_byte_order(ar, p, sizeof(Ts)),
             std::memcpy(&ts, p, sizeof(Ts)), p += sizeof(Ts)),
            ...);
    }
}    // namespace hpx::serialization::detail
