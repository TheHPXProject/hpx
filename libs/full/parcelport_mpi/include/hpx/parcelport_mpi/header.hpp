//  Copyright (c) 2013-2024 Hartmut Kaiser
//  Copyright (c) 2013-2015 Thomas Heller
//  Copyright (c)      2023 Jiakun Yan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_MPI)
#include <hpx/assert.hpp>
#include <hpx/modules/parcelset.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <utility>
#endif

namespace hpx::parcelset::policies::mpi {

    struct header
    {
        struct header_format_t
        {
            // signature for assert_valid
            int signature;
            // tag
            int tag;
#if defined(HPX_HAVE_PARCEL_PROFILING)
            // id of the first parcel of the message and number of parcels;
            // kept at byte offset 8, so that a tool recording the header
            // message in the transport can link it to its parcels
            std::uint64_t parcel_id_msb;
            std::uint64_t parcel_id_lsb;
            std::uint64_t num_parcels;
#endif
            // non-zero-copy chunk size
            size_t numbytes_tchunk;
            // transmission chunk size
            size_t numbytes_nonzero_copy;
            // how many bytes in total (including zero-copy and non-zero-copy chunks)
            size_t numbytes;
            // zero-copy chunk number
            int numchunks_zero_copy;
            // non-zero-copy chunk number
            int numchunks_nonzero_copy;
            // enable ack handshakes
            bool enable_ack_handshake;
            // whether piggyback data
            bool piggy_back_flag_data;
            // whether piggyback transmission chunk
            bool piggy_back_flag_tchunk;
        };

#if defined(HPX_HAVE_PARCEL_PROFILING)
        static_assert(offsetof(header_format_t, parcel_id_msb) == 8,
            "tools read the parcel id at byte offset 8 of the header");
#endif

        // The largest header message that is sent, and the size of the buffers
        // it is received in. Sender and receiver have to use the same value.
        // A header message always holds the fixed part, even if the threshold
        // is smaller.
        static constexpr size_t get_max_header_size(
            size_t zero_copy_serialization_threshold) noexcept
        {
            return (std::max) (zero_copy_serialization_threshold,
                sizeof(header_format_t));
        }

        template <typename buffer_type, typename ChunkType>
        static size_t get_header_size(
            parcel_buffer<buffer_type, ChunkType> const& buffer,
            size_t max_header_size) noexcept
        {
            HPX_ASSERT(max_header_size >= sizeof(header_format_t));

            size_t current_header_size = sizeof(header_format_t);
            if (buffer.data_.size() <= (max_header_size - current_header_size))
            {
                current_header_size += buffer.data_.size();
            }
            int const num_zero_copy_chunks = buffer.num_chunks_.first;
            [[maybe_unused]] int num_non_zero_copy_chunks =
                buffer.num_chunks_.second;
            if (num_zero_copy_chunks != 0)
            {
                HPX_ASSERT(buffer.transmission_chunks_.size() ==
                    static_cast<std::size_t>(
                        num_zero_copy_chunks + num_non_zero_copy_chunks));
                std::size_t tchunk_size = buffer.transmission_chunks_.size() *
                    sizeof(typename parcel_buffer<buffer_type,
                        ChunkType>::transmission_chunk_type);
                if (tchunk_size <= max_header_size - current_header_size)
                {
                    current_header_size += tchunk_size;
                }
            }
            return current_header_size;
        }

        template <typename buffer_type, typename ChunkType>
        header(parcel_buffer<buffer_type, ChunkType> const& buffer,
            void* header_buffer, size_t max_header_size) noexcept
        {
            HPX_ASSERT(max_header_size >= sizeof(header_format_t));
            data_ = static_cast<char*>(header_buffer);
            auto* p_format_ = static_cast<header_format_t*>(header_buffer);
            memset(data_, 0, sizeof(header_format_t));
            std::size_t size = buffer.data_.size();
            std::size_t numbytes = buffer.data_size_;
            HPX_ASSERT(buffer.num_chunks_.first <=
                (std::numeric_limits<std::uint32_t>::max)());
            HPX_ASSERT(buffer.num_chunks_.second <=
                (std::numeric_limits<std::uint32_t>::max)());
            int const num_zero_copy_chunks = buffer.num_chunks_.first;
            int const num_non_zero_copy_chunks = buffer.num_chunks_.second;

            p_format_->signature = MAGIC_SIGNATURE;
#if defined(HPX_HAVE_PARCEL_PROFILING)
            p_format_->parcel_id_msb = buffer.parcel_id_msb_;
            p_format_->parcel_id_lsb = buffer.parcel_id_lsb_;
            p_format_->num_parcels = buffer.num_parcels_;
#endif
            p_format_->numbytes_nonzero_copy = size;
            p_format_->numbytes = numbytes;
            p_format_->numchunks_zero_copy = num_zero_copy_chunks;
            p_format_->numchunks_nonzero_copy = num_non_zero_copy_chunks;
            p_format_->piggy_back_flag_data = false;
            p_format_->piggy_back_flag_tchunk = false;

            size_t current_header_size = sizeof(header_format_t);
            if (buffer.data_.size() <= (max_header_size - current_header_size))
            {
                p_format_->piggy_back_flag_data = true;
                std::memcpy(
                    &data_[current_header_size], &buffer.data_[0], size);
                current_header_size += size;
            }
            if (num_zero_copy_chunks != 0)
            {
                HPX_ASSERT(buffer.transmission_chunks_.size() ==
                    static_cast<std::size_t>(
                        num_zero_copy_chunks + num_non_zero_copy_chunks));
                std::size_t const tchunk_size =
                    buffer.transmission_chunks_.size() *
                    sizeof(typename parcel_buffer<buffer_type,
                        ChunkType>::transmission_chunk_type);
                HPX_ASSERT(tchunk_size <= (std::numeric_limits<int>::max)());
                p_format_->numbytes_tchunk = tchunk_size;
                if (tchunk_size <= max_header_size - current_header_size)
                {
                    p_format_->piggy_back_flag_tchunk = true;
                    std::memcpy(&data_[current_header_size],
                        buffer.transmission_chunks_.data(), tchunk_size);
                }
            }
        }

        header() noexcept
        {
            data_ = nullptr;
        }

        explicit header(char* header_buffer) noexcept
        {
            data_ = header_buffer;
        }

        void reset() noexcept
        {
            data_ = nullptr;
        }

        [[nodiscard]] bool valid() const noexcept
        {
            return data_ != nullptr && signature() == MAGIC_SIGNATURE;
        }

        void assert_valid() const noexcept
        {
            HPX_ASSERT(valid());
        }

        [[nodiscard]] char* data() const noexcept
        {
            return data_;
        }

        [[nodiscard]] size_t size() const noexcept
        {
            return sizeof(header_format_t) + piggy_back_size();
        }

        [[nodiscard]] int signature() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)->signature;
        }

        void set_ack_handshakes(bool enable_ack_handshakes) const noexcept
        {
            reinterpret_cast<header_format_t*>(data_)->enable_ack_handshake =
                enable_ack_handshakes;
        }

        [[nodiscard]] bool get_ack_handshakes() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)
                ->enable_ack_handshake;
        }

        void set_tag(int const tag) const noexcept
        {
            reinterpret_cast<header_format_t*>(data_)->tag = tag;
        }

        [[nodiscard]] int get_tag() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)->tag;
        }

#if defined(HPX_HAVE_PARCEL_PROFILING)
        [[nodiscard]] std::uint64_t parcel_id_msb() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)->parcel_id_msb;
        }

        [[nodiscard]] std::uint64_t parcel_id_lsb() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)->parcel_id_lsb;
        }

        [[nodiscard]] std::uint64_t num_parcels() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)->num_parcels;
        }
#endif

        [[nodiscard]] size_t numbytes_nonzero_copy() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)
                ->numbytes_nonzero_copy;
        }

        [[nodiscard]] size_t numbytes_tchunk() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)->numbytes_tchunk;
        }

        [[nodiscard]] size_t numbytes() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)->numbytes;
        }

        [[nodiscard]] int num_zero_copy_chunks() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)
                ->numchunks_zero_copy;
        }

        [[nodiscard]] int num_non_zero_copy_chunks() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)
                ->numchunks_nonzero_copy;
        }

        [[nodiscard]] bool piggy_back_flag_data() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)
                ->piggy_back_flag_data;
        }

        [[nodiscard]] bool piggy_back_flag_tchunk() const noexcept
        {
            return reinterpret_cast<header_format_t*>(data_)
                ->piggy_back_flag_tchunk;
        }

        [[nodiscard]] char* piggy_back_address() const noexcept
        {
            if (piggy_back_flag_data() || piggy_back_flag_tchunk())
                return &data_[sizeof(header_format_t)];
            return nullptr;
        }

        [[nodiscard]] size_t piggy_back_size() const noexcept
        {
            size_t result = 0;
            if (piggy_back_flag_data())
                result += numbytes_nonzero_copy();
            if (piggy_back_flag_tchunk())
                result += numbytes_tchunk();
            return result;
        }

        [[nodiscard]] char* piggy_back_data() const noexcept
        {
            if (piggy_back_flag_data())
                return &data_[sizeof(header_format_t)];
            return nullptr;
        }

        [[nodiscard]] char* piggy_back_tchunk() const noexcept
        {
            size_t current_header_size = sizeof(header_format_t);
            if (!piggy_back_flag_tchunk())
                return nullptr;
            if (piggy_back_flag_data())
                current_header_size += numbytes_nonzero_copy();
            return &data_[current_header_size];
        }

    private:
        // random magic number for assert_valid
        static constexpr int MAGIC_SIGNATURE = 19527;
        char* data_;
    };
}    // namespace hpx::parcelset::policies::mpi

#endif
