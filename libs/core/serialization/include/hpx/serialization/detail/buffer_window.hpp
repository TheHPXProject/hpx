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

    // Lets an archive save or load a value without calling its container (see
    // output_archive::save_binary and input_archive::load_binary): it copies
    // the value directly to or from the memory of the container, or, for a
    // container of the preprocessing step, only counts its bytes. The
    // container opens the window where the next value changes neither its
    // chunks nor its size, and closes it otherwise.
    HPX_CXX_CORE_EXPORT class buffer_window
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

        // Loads the count bytes of a value into address if the window holds
        // them, after its type tag if expected isn't none. Returns the number
        // of bytes loaded, 0 if the container has to load them: also if the
        // type tag isn't the expected one, so that the container reports the
        // mismatch. count must not be 0.
        [[nodiscard]] std::size_t try_load(fundamental_types const expected,
            void* address, std::size_t const count) noexcept
        {
            std::size_t const type_info_size =
                expected != fundamental_types::none ? sizeof(expected) : 0;
            std::size_t const size = type_info_size + count;

            if (HPX_UNLIKELY(current_ + size > limit_))
            {
                return 0;
            }

            char const* data = data_ + current_;
            if (type_info_size != 0)
            {
                fundamental_types t;
                copy_serialized_data(&t, data, sizeof(t));
                if (HPX_UNLIKELY(t != expected))
                {
                    return 0;
                }
            }
            copy_serialized_data(address, data + type_info_size, count);

            current_ += size;
            return size;
        }

        // Whether the window holds the bytes of count elements. The container
        // may hold more.
        [[nodiscard]] bool holds(std::size_t const count,
            std::size_t const element_size) const noexcept
        {
            return current_ <= limit_ &&
                count <= (limit_ - current_) / element_size;
        }

        // values are written to data, up to (excluding) the position limit
        void write_to(char* data, std::size_t const limit) noexcept
        {
            data_ = data;
            limit_ = limit;
            count_ = nullptr;
        }

        // values are read from data, up to (excluding) the position limit
        void read_from(char const* data, std::size_t const limit) noexcept
        {
            // only try_load uses the memory, which doesn't change it
            data_ = const_cast<char*>(data);
            limit_ = limit;
            count_ = nullptr;
        }

        // the bytes of values are added to count
        void count_into(std::size_t* count) noexcept
        {
            limit_ = 0;
            count_ = count;
        }

        // the container saves or loads all values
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

        // the position the next value is saved at or loaded from
        std::size_t current_ = 0;

    private:
        char* data_ = nullptr;
        std::size_t limit_ = 0;
        std::size_t* count_ = nullptr;
    };
}    // namespace hpx::serialization::detail
