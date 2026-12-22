//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2014 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/allocator_support.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/serialization.hpp>

#include <hpx/modules/parcelset_base.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <memory>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset {

    namespace detail {

        // the device conduit's sends of a message (see call_for_each.hpp)
        struct conduit_sends;
        struct message_credits;
    }    // namespace detail

    // The data of a message. resize() doesn't zero the bytes it adds:
    // encode_parcels sizes the buffer before writing all of it, and the
    // receivers size it before reading the message into it.
    HPX_CXX_EXPORT using parcel_data_type =
        std::vector<char, util::default_init_allocator<char>>;

    HPX_CXX_EXPORT template <typename BufferType = parcel_data_type,
        typename ChunkType = serialization::serialization_chunk>
    struct parcel_buffer
    {
        using count_chunks_type = std::pair<std::uint32_t, std::uint32_t>;
        using transmission_chunk_type = std::pair<std::uint64_t, std::uint64_t>;
        using allocator_type = typename BufferType::allocator_type;

        explicit parcel_buffer(
            allocator_type const& allocator = allocator_type())
          : data_(allocator)
          , num_chunks_(count_chunks_type(0, 0))
          , size_(0)
          , data_size_(0)
          , header_size_(0)
        {
        }

        explicit parcel_buffer(BufferType const& data,
            allocator_type const& allocator = allocator_type())
          : data_(data, allocator)
          , num_chunks_(count_chunks_type(0, 0))
          , size_(0)
          , data_size_(0)
          , header_size_(0)
        {
        }

        explicit parcel_buffer(BufferType&& data,
            allocator_type const& /*allocator*/ = allocator_type())
          : data_(HPX_MOVE(data))
          , num_chunks_(count_chunks_type(0, 0))
          , size_(0)
          , data_size_(0)
          , header_size_(0)
        {
        }

        parcel_buffer(parcel_buffer&& other) = default;
        parcel_buffer& operator=(parcel_buffer&& other) = default;

        void clear()
        {
            data_.clear();
            chunks_.clear();
            transmission_chunks_.clear();
            num_chunks_ = count_chunks_type(0, 0);
            size_ = 0;
            data_size_ = 0;
            header_size_ = 0;
            conduit_sends_.reset();
#if defined(HPX_HAVE_PARCEL_PROFILING)
            parcel_id_msb_ = 0;
            parcel_id_lsb_ = 0;
            num_parcels_ = 0;
#endif
            message_credits_.reset();
            message_credits_transferred_.reset();
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            data_point_ = parcelset::data_point();
#endif
        }

        /// Record a failed write after the archive may have reached a TCP
        /// receiver. The receiver can decode the archive before its chunks.
        /// Once it can decode, the sender cannot know whether the receiver
        /// owns the IDs. Conservatively leave their cleanup to the receiver
        /// to avoid returning the same credits twice.
        void note_written(std::size_t bytes) noexcept
        {
            if (message_credits_transferred_ == nullptr)
            {
                return;
            }

            std::size_t const archive_end = sizeof(size_) + sizeof(data_size_) +
                sizeof(num_chunks_) +
                transmission_chunks_.size() * sizeof(transmission_chunk_type) +
                data_.size();
            if (bytes >= archive_end)
            {
                message_credits_transferred_->store(
                    true, std::memory_order_release);
            }
        }

        BufferType data_;

        std::vector<ChunkType> chunks_;
        std::vector<transmission_chunk_type> transmission_chunks_;

        // pair of (zero-copy, non-zero-copy) chunks
        count_chunks_type num_chunks_;

        // non-zero-copy chunk size (data_.size())
        std::uint64_t size_;

        // how many bytes in total (including zero-copy and non-zero-copy chunks)
        std::uint64_t data_size_;
        std::uint64_t header_size_;

        // the device conduit's sends, if it sends some of the message's
        // chunks: the write handlers wait for them (see encode_parcels)
        std::shared_ptr<detail::conduit_sends> conduit_sends_;

#if defined(HPX_HAVE_PARCEL_PROFILING)
        // id of the first parcel of the message and number of parcels, for
        // parcelports that pass them on in their message header
        std::uint64_t parcel_id_msb_ = 0;
        std::uint64_t parcel_id_lsb_ = 0;
        std::uint64_t num_parcels_ = 0;
#endif
        // Credits serialized into this message, retained through its write.
        std::shared_ptr<detail::message_credits> message_credits_;

        // Shared with the write callback so a transport can record that the
        // receiver may already have decoded the archive after a partial write.
        std::shared_ptr<std::atomic<bool>> message_credits_transferred_;

        /// Counters and their data containers.
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        parcelset::data_point data_point_;
#endif
    };
}    // namespace hpx::parcelset

#endif
