//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2014 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/serialization/binary_filter.hpp>
#include <hpx/serialization/container.hpp>
#include <hpx/serialization/serialization_chunk.hpp>
#include <hpx/serialization/traits/serialization_access_data.hpp>

#include <cstddef>    // for size_t
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <limits>
#include <memory>
#include <vector>
#endif

namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT template <typename Container>
    struct input_container final : erased_input_container
    {
    private:
        using access_traits = traits::serialization_access_data<Container>;

        [[nodiscard]] constexpr std::size_t get_chunk_size(
            std::size_t const chunk) const noexcept
        {
            return (*chunks_)[chunk].size_;
        }

        [[nodiscard]] constexpr chunk_type get_chunk_type(
            std::size_t const chunk) const noexcept
        {
            return (*chunks_)[chunk].type_;
        }

        constexpr chunk_data const& get_chunk_data(
            std::size_t const chunk) const noexcept
        {
            return (*chunks_)[chunk].data_;
        }

        constexpr chunk_data& get_chunk_data(std::size_t const chunk) noexcept
        {
            return (*chunks_)[chunk].data_;
        }

        [[nodiscard]] constexpr std::size_t get_num_chunks() const noexcept
        {
            return chunks_->size();
        }

    public:
        input_container(
            Container const& cont, std::size_t const inbound_data_size) noexcept
          : cont_(cont)
          , decompressed_size_(inbound_data_size)
          , zero_copy_serialization_threshold_(
                HPX_ZERO_COPY_SERIALIZATION_THRESHOLD)
          , chunks_(nullptr)
          , current_chunk_(static_cast<std::size_t>(-1))
          , chunk_start_(0)
        {
            update_window();
        }

        input_container(Container const& cont,
            std::vector<serialization_chunk>* chunks,
            std::size_t const inbound_data_size) noexcept
          : cont_(cont)
          , decompressed_size_(inbound_data_size)
          , zero_copy_serialization_threshold_(
                HPX_ZERO_COPY_SERIALIZATION_THRESHOLD)
          , chunks_(nullptr)
          , current_chunk_(static_cast<std::size_t>(-1))
          , chunk_start_(0)
        {
            if (chunks && chunks->size() != 0)
            {
                chunks_ = chunks;
                current_chunk_ = 0;
            }
            update_window();
        }

        void set_filter(binary_filter* filter) override
        {
            filter_.reset(filter);
            if (filter)
            {
                window_.current_ = access_traits::init_data(
                    cont_, filter_.get(), window_.current_, decompressed_size_);

                if (decompressed_size_ < window_.current_)
                {
                    HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                        "input_container::set_filter",
                        "archive data binary stream is too short");
                }
            }
            update_window();
        }

        void set_zero_copy_serialization_threshold(
            std::size_t const zero_copy_serialization_threshold) override
        {
            zero_copy_serialization_threshold_ =
                zero_copy_serialization_threshold;
            if (zero_copy_serialization_threshold_ == 0)
            {
                zero_copy_serialization_threshold_ =
                    HPX_ZERO_COPY_SERIALIZATION_THRESHOLD;
            }
        }

        [[nodiscard]] std::size_t get_zero_copy_serialization_threshold()
            const noexcept override
        {
            return zero_copy_serialization_threshold_;
        }

        std::size_t load_binary(detail::fundamental_types const expected,
            void* address, std::size_t count) override
        {
            HPX_ASSERT(address != nullptr || count == 0);

            next_chunk_if_complete();

            std::size_t type_info_count = 0;
            if (filter_)
            {
                if (expected != detail::fundamental_types::none)
                {
                    detail::fundamental_types t;
                    filter_->load(&t, sizeof(t));
                    if (t != expected)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                            "input_container::load_binary",
                            "Unexpected type found in received buffer (actual: "
                            "{}, expected: {}).",
                            static_cast<std::uint8_t>(t),
                            static_cast<std::uint8_t>(expected));
                    }
                    type_info_count = sizeof(t);
                }

                if (address)
                {
                    filter_->load(address, count);
                }
                return count + type_info_count;
            }

            if (expected != detail::fundamental_types::none)
            {
                type_info_count = sizeof(detail::fundamental_types);
            }

            std::size_t new_current =
                window_.current_ + count + type_info_count;
            if (new_current > access_traits::size(cont_))
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "input_container::load_binary",
                    "archive data binary stream is too short");
            }

            if (expected != detail::fundamental_types::none)
            {
                detail::fundamental_types t;
                access_traits::read(cont_, sizeof(t), window_.current_, &t);
                if (t != expected)
                {
                    HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                        "input_container::load_binary",
                        "Unexpected type found in received buffer (actual: "
                        "{}, expected: {}).",
                        static_cast<std::uint8_t>(t),
                        static_cast<std::uint8_t>(expected));
                }
            }

            if (address)
            {
                access_traits::read(
                    cont_, count, window_.current_ + type_info_count, address);
            }

            window_.current_ = new_current;

            count += type_info_count;
            if (chunks_ != nullptr)
            {
                // the chunk table comes from the sending side: a data stream
                // longer than the chunks account for must not index past it
                if (current_chunk_ >= get_num_chunks())
                {
                    HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                        "input_container::load_binary",
                        "archive data binary stream structure mismatch");
                }

                // make sure we switch to the next serialization_chunk if
                // necessary
                std::size_t const read_from_chunk =
                    window_.current_ - chunk_start_;
                std::size_t const current_chunk_size =
                    get_chunk_size(current_chunk_);
                if (current_chunk_size != 0 &&
                    read_from_chunk >= current_chunk_size)
                {
                    // raise an error if we read past the serialization_chunk
                    if (read_from_chunk > current_chunk_size)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                            "input_container::load_binary",
                            "archive data binary stream structure "
                            "mismatch");
                    }
                    ++current_chunk_;
                    chunk_start_ = window_.current_;
                }
            }

            update_window();
            return count;
        }

        std::size_t load_binary_chunk(detail::fundamental_types const expected,
            void* address, std::size_t const count,
            bool const allow_zero_copy_receive,
            chunk_memory const memory) override
        {
            HPX_ASSERT(static_cast<std::int64_t>(count) >= 0);

            next_chunk_if_complete();

            if (chunks_ == nullptr ||
                count < zero_copy_serialization_threshold_ || filter_)
            {
                // device memory must not be written on the host
                HPX_ASSERT(memory == chunk_memory::host);
                // fall back to serialization_chunk-less archive
                return this->input_container::load_binary(
                    expected, address, count);
            }

            // verify type information if needed
            std::size_t type_info_size = 0;
            if (expected != detail::fundamental_types::none)
            {
                type_info_size =
                    this->input_container::load_binary(expected, nullptr, 0);
            }

            // the chunk table comes from the sending side, so check both the
            // index and the type of the chunk before using it
            if (current_chunk_ >= get_num_chunks())
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "input_container::load_binary_chunk",
                    "archive data binary stream structure mismatch");
            }

            auto const current_type = get_chunk_type(current_chunk_);
            if (current_type != chunk_type::chunk_type_pointer &&
                current_type != chunk_type::chunk_type_const_pointer)
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "input_container::load_binary_chunk",
                    "archive data binary stream data chunk type mismatch");
            }

            if (get_chunk_size(current_chunk_) != count)
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "input_container::load_binary_chunk",
                    "archive data binary stream data chunk size mismatch");
            }

            if (allow_zero_copy_receive)
            {
                // Receive-side placement only applies to mutable pointer
                // chunks allocated for networking to fill in.
                HPX_ASSERT(current_type == chunk_type::chunk_type_pointer);
                auto*& buffer = get_chunk_data(current_chunk_).pos_;
                // If the receiving end supports zero-copy serialization of
                // larger chunks, the de-serialization pass should not copy
                // the data, but simply return the address of the buffer
                // where the data will be placed by the networking layer.
                HPX_ASSERT(buffer == nullptr);
                buffer = address;
                (*chunks_)[current_chunk_].memory_ = memory;
            }
            else
            {
                // device memory must not be written on the host
                HPX_ASSERT(memory == chunk_memory::host);
                // Unfortunately we can't implement a zero-copy policy on
                // the receiving end as the parcelport doesn't support this.
                // The memory was already allocated by the serialization
                // code, thus we copy the received data. Use the active
                // union member for the chunk kind (#812).
                void const* buffer =
                    current_type == chunk_type::chunk_type_const_pointer ?
                    get_chunk_data(current_chunk_).cpos_ :
                    get_chunk_data(current_chunk_).pos_;
                HPX_ASSERT(buffer != nullptr);
                detail::copy_serialized_data(address, buffer, count);
            }
            ++current_chunk_;
            chunk_start_ = window_.current_;
            update_window();

            // we have read data from the main serialization chunk only if the
            // type information was stored
            return type_info_size;
        }

        [[nodiscard]] std::size_t bytes_left() const noexcept override
        {
            if (filter_)
            {
                return (std::numeric_limits<std::size_t>::max)();
            }
            return access_traits::size(cont_) - window_.current_;
        }

        [[nodiscard]] bool next_is_chunk(
            std::size_t const size) const noexcept override
        {
            if (chunks_ == nullptr || size < zero_copy_serialization_threshold_)
            {
                return false;
            }

            std::size_t next = current_chunk_;
            if (next < get_num_chunks() &&
                get_chunk_type(next) == chunk_type::chunk_type_index)
            {
                // Only the type of the data and the marker of a device
                // transport (with its type) may come before the chunk.
                constexpr std::size_t max_prefix =
                    2 * sizeof(detail::fundamental_types) +
                    sizeof(std::uint8_t);
                std::size_t const read_from_chunk =
                    window_.current_ - chunk_start_;
                if (get_chunk_size(next) > read_from_chunk + max_prefix)
                {
                    return false;
                }
                ++next;
            }
            return next < get_num_chunks() &&
                get_chunk_type(next) != chunk_type::chunk_type_index &&
                get_chunk_size(next) == size;
        }

    private:
        // The archive loads values through the window (see
        // input_archive::load_binary) without telling the container, up to
        // the end of the current chunk of the main buffer: the container
        // switches to the next chunk once it is called again.
        void next_chunk_if_complete() noexcept
        {
            if (chunks_ != nullptr && current_chunk_ < get_num_chunks())
            {
                std::size_t const current_chunk_size =
                    get_chunk_size(current_chunk_);
                if (current_chunk_size != 0 &&
                    window_.current_ - chunk_start_ == current_chunk_size)
                {
                    ++current_chunk_;
                    chunk_start_ = window_.current_;
                }
            }
        }

        // The archive reads directly from the memory of the container (if its
        // access traits give it) up to the end of the current chunk of the
        // main buffer, unless the data goes through a filter.
        void update_window() noexcept
        {
            if constexpr (requires { access_traits::direct_read_data(cont_); })
            {
                if (filter_)
                {
                    window_.close();
                    return;
                }

                std::size_t limit = access_traits::size(cont_);
                if (chunks_ != nullptr)
                {
                    if (current_chunk_ >= get_num_chunks() ||
                        get_chunk_type(current_chunk_) !=
                            chunk_type::chunk_type_index)
                    {
                        window_.close();
                        return;
                    }

                    std::size_t const current_chunk_size =
                        get_chunk_size(current_chunk_);
                    if (current_chunk_size != 0)
                    {
                        limit = (std::min) (limit,
                            chunk_start_ + current_chunk_size);
                    }
                }
                window_.read_from(
                    access_traits::direct_read_data(cont_), limit);
            }
        }

        Container const& cont_;
        std::unique_ptr<binary_filter> filter_;
        std::size_t decompressed_size_;
        std::size_t zero_copy_serialization_threshold_;

        std::vector<serialization_chunk>* chunks_;
        std::size_t current_chunk_;

        // where the current chunk of the main buffer starts in it
        std::size_t chunk_start_;
    };
}    // namespace hpx::serialization
