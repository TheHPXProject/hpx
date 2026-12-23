//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/basic_archive.hpp>
#include <hpx/serialization/detail/copy_serialized_data.hpp>

#include <cstddef>

namespace hpx::serialization::detail {

    // Lets an archive save a value without calling its container (see
    // output_archive::save_binary): it writes the value directly into the
    // memory of the container, or only counts its bytes for a container of
    // the preprocessing step. The container opens the window where the next
    // value changes neither its chunks nor its size, and closes it otherwise.
    HPX_CXX_CORE_EXPORT class output_window
    {
    public:
        // Saves the type tag t (unless it is none) and the count bytes at
        // address if the window has room for them. Returns the number of bytes
        // saved, 0 if the container has to save them. count must not be 0.
        [[nodiscard]] std::size_t try_save(fundamental_types const t,
            void const* address, std::size_t const count) noexcept
        {
            std::size_t const type_info_size =
                t != fundamental_types::none ? sizeof(t) : 0;
            std::size_t const size = type_info_size + count;

            if (HPX_LIKELY(current_ + size <= limit_))
            {
                char* data = data_ + current_;
                if (type_info_size != 0)
                {
                    copy_serialized_data(data, &t, sizeof(t));
                }
                copy_serialized_data(data + type_info_size, address, count);
            }
            else if (count_ != nullptr)
            {
                *count_ += size;
            }
            else
            {
                return 0;
            }

            current_ += size;
            return size;
        }

        // values are written to data, up to (excluding) the position limit
        void write_to(char* data, std::size_t const limit) noexcept
        {
            data_ = data;
            limit_ = limit;
            count_ = nullptr;
        }

        // the bytes of values are added to count
        void count_into(std::size_t* count) noexcept
        {
            limit_ = 0;
            count_ = count;
        }

        // the container saves all values
        void close() noexcept
        {
            limit_ = 0;
            count_ = nullptr;
        }

        // Whether the window still fits a container whose memory is data, up
        // to (excluding) the position limit: true if it doesn't write directly
        [[nodiscard]] bool fits(
            char const* data, std::size_t const limit) const noexcept
        {
            return limit_ == 0 || (data_ == data && limit_ == limit);
        }

        // the position the next value is saved at
        std::size_t current_ = 0;

    private:
        char* data_ = nullptr;
        std::size_t limit_ = 0;
        std::size_t* count_ = nullptr;
    };
}    // namespace hpx::serialization::detail
