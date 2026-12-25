//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/config/endian.hpp>
#include <hpx/serialization/config/defines.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <cstring>
#endif

namespace hpx::serialization::detail {

    // The first bytes of an archive, written and read as one block: the
    // version of the archive format, the byte order of the sender (needed to
    // read the rest), whether a filter follows the header, and the archive's
    // flags and zero-copy threshold (0 if there is none) in the sender's byte
    // order.
    HPX_CXX_CORE_EXPORT struct archive_header
    {
        static constexpr std::size_t size = 16;

        // the version of the archive format this code writes and reads
        static constexpr std::uint8_t current_version = 1;

        std::uint8_t version = current_version;
        bool endian_big = false;
        bool has_filter = false;
        std::uint32_t flags = 0;
        std::uint64_t zero_copy_serialization_threshold = 0;

        // the flags and the threshold are stored in the archive's byte order:
        // write converts them from ours, read back to ours (only if the
        // serialization supports that, the input archive rejects an archive
        // in the other byte order otherwise)
        void write(std::byte (&data)[size]) const noexcept
        {
            data[0] = static_cast<std::byte>(version);
            data[1] = static_cast<std::byte>(endian_big);
            data[2] = static_cast<std::byte>(has_filter);
            data[3] = std::byte(0);
            std::memcpy(data + 4, &flags, sizeof(flags));
            std::memcpy(data + 8, &zero_copy_serialization_threshold,
                sizeof(zero_copy_serialization_threshold));
            convert_byte_order(data);
        }

        void read(std::byte (&data)[size]) noexcept
        {
            version = static_cast<std::uint8_t>(data[0]);
            endian_big = data[1] != std::byte(0);
            has_filter = data[2] != std::byte(0);
            convert_byte_order(data);
            std::memcpy(&flags, data + 4, sizeof(flags));
            std::memcpy(&zero_copy_serialization_threshold, data + 8,
                sizeof(zero_copy_serialization_threshold));
        }

    private:
        // reverses the bytes of the flags and of the threshold in data if the
        // archive's byte order differs from ours
        void convert_byte_order([[maybe_unused]] std::byte* data) const noexcept
        {
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
            if (endian_big != (endian::native == endian::big))
            {
                std::reverse(data + 4, data + 8);
                std::reverse(data + 8, data + size);
            }
#endif
        }
    };
}    // namespace hpx::serialization::detail
