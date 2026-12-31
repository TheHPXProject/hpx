//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2011-2015 Thomas Heller
//  Copyright (c) 2007 Richard D Guidry Jr
//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2011 Katelyn Kufahl
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/timing.hpp>

#include <hpx/parcelset/detail/call_for_each.hpp>
#include <hpx/parcelset/device_conduit.hpp>
#include <hpx/parcelset/parcel.hpp>
#include <hpx/parcelset/parcelset_fwd.hpp>

#if ASIO_HAS_BOOST_THROW_EXCEPTION != 0
#include <boost/exception/exception.hpp>
#endif

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset {

    namespace detail {

#if defined(HPX_HAVE_LOGGING)
        ///////////////////////////////////////////////////////////////////
        constexpr char to_digit(int number) noexcept
        {
            char const number_tmp = static_cast<char>(number);
            if (number >= 0 && number <= 9)
            {
                return static_cast<char>(number_tmp + '0');
            }
            return static_cast<char>(number_tmp - 10 + 'A');
        }

        constexpr void convert_byte(
            std::uint8_t b, char* buffer, char const* /* end */) noexcept
        {
            *buffer++ = to_digit((b & 0xF0) >> 4);
            *buffer = to_digit(b & 0x0F);
        }

        template <typename Buffer>
        std::string binary_archive_content(Buffer const& buffer)
        {
            std::string result;
            if (LPT_ENABLED(debug))
            {
                result.reserve(buffer.data_.size() * 2 + 1);
                for (std::uint8_t const byte : buffer.data_)
                {
                    char b[3] = {0};
                    convert_byte(byte, &b[0], &b[3]);
                    result += b;
                }
            }
            return result;
        }
#endif

        template <typename Buffer>
        void encode_finalize(Buffer& buffer, std::size_t arg_size)
        {
            buffer.size_ = buffer.data_.size();
            buffer.data_size_ = arg_size;

#if defined(HPX_HAVE_LOGGING)
            LPT_(debug) << binary_archive_content(buffer);
#endif

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            parcelset::data_point& data = buffer.data_point_;
            data.bytes_ = buffer.data_.size();
            data.raw_bytes_ = arg_size;
#endif
            // prepare chunk data for transmission, the transmission_chunks data
            // first holds all zero-copy, then all non-zero-copy chunk infos
            using transmission_chunk_type =
                typename Buffer::transmission_chunk_type;
            using count_chunks_type = typename Buffer::count_chunks_type;

            std::vector<transmission_chunk_type>& chunks =
                buffer.transmission_chunks_;

            chunks.clear();
            chunks.reserve(buffer.chunks_.size());

            std::size_t index = 0;
            for (serialization::serialization_chunk& c : buffer.chunks_)
            {
                if (c.type_ == serialization::chunk_type::chunk_type_pointer ||
                    c.type_ ==
                        serialization::chunk_type::chunk_type_const_pointer)
                {
                    chunks.push_back(transmission_chunk_type(index, c.size_));
                }
                ++index;
            }

            buffer.num_chunks_ =
                count_chunks_type(static_cast<std::uint32_t>(chunks.size()),
                    static_cast<std::uint32_t>(
                        buffer.chunks_.size() - chunks.size()));
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            data.num_zchunks_ += chunks.size();
            data.num_zchunks_per_msg_max_ =
                (std::max) (data.num_zchunks_per_msg_max_,
                    static_cast<std::int64_t>(chunks.size()));
            for (auto& chunk : chunks)
            {
                data.size_zchunks_total_ += chunk.second;
                data.size_zchunks_max_ = (std::max) (data.size_zchunks_max_,
                    static_cast<std::int64_t>(chunk.second));
            }
#endif

            if (!chunks.empty())
            {
                // the remaining number of chunks are non-zero-copy
                for (serialization::serialization_chunk& c : buffer.chunks_)
                {
                    if (c.type_ == serialization::chunk_type::chunk_type_index)
                    {
                        chunks.push_back(
                            transmission_chunk_type(c.data_.index_, c.size_));
                    }
                }
            }
        }

        // the single pass of encode_parcel_optimistic, which may throw
        template <typename Buffer>
        bool encode_parcel_single_pass(parcelport& pp, parcelset::parcel& p,
            Buffer& buffer, int archive_flags, std::size_t initial_size)
        {
            // The buffer is sized to initial_size (by default 512 bytes,
            // which most small parcels fit into; a parcelport may pass what
            // it sends in one go), not only reserved, so that save_binary
            // copies each value into it (the archive's window covers the size
            // of the container, not its capacity) instead of resizing the
            // vector by a few bytes for each one, as encode_parcels presizes
            // the buffer of a message. flush trims the room that isn't used.
            // The vector's allocator doesn't initialize its bytes.
            buffer.data_.resize(initial_size);

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            hpx::chrono::high_resolution_timer const timer;
#endif
            serialization::output_archive archive(buffer.data_, archive_flags,
                &buffer.chunks_, nullptr,
                pp.get_zero_copy_serialization_threshold());
            archive.enable_optimistic_save();

            // the parcel's size leaves out the parcel count of the message, as
            // in the preprocessing pass
            std::size_t const header_size = archive.bytes_written();
            std::size_t const num_parcels = 1;
            archive << num_parcels;    //-V128
            std::size_t const parcel_start = archive.bytes_written();

#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
            std::size_t const archive_pos = archive.current_pos();
            std::int64_t const serialize_time = timer.elapsed_nanoseconds();
#endif
            archive << p;
            if (archive.needs_await())
            {
                return false;
            }
            LPT_(debug) << p;

#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
            parcelset::data_point action_data;
            action_data.bytes_ = archive.current_pos() - archive_pos;
            action_data.serialization_time_ =
                timer.elapsed_nanoseconds() - serialize_time;
            action_data.num_parcels_ = 1;
#endif
            archive.flush();

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            buffer.data_point_.serialization_time_ =
                timer.elapsed_nanoseconds();
            buffer.data_point_.num_parcels_ = 1;
#endif
            // the preprocessing pass writes the data of zero-copy chunks into
            // the archive, so it counts in the size
            std::size_t size =
                header_size + archive.bytes_written() - parcel_start;
            for (serialization::serialization_chunk const& c : buffer.chunks_)
            {
                if (c.type_ != serialization::chunk_type::chunk_type_index)
                {
                    size += c.size_;
                }
            }
            p.size() = size;
            p.buffer_size() = archive.bytes_written() - parcel_start;
            HPX_ASSERT(p.buffer_size() <= p.size());
            p.num_chunks() = buffer.chunks_.size();
#if defined(HPX_HAVE_PARCEL_PROFILING)
            buffer.parcel_id_msb_ = p.parcel_id().get_msb();
            buffer.parcel_id_lsb_ = p.parcel_id().get_lsb();
            buffer.num_parcels_ = 1;
#endif
            encode_finalize(buffer, archive.bytes_written());

#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
            // only now that nothing can throw anymore: the usual path counts
            // a parcel whose single pass failed
            pp.add_sent_data(p.get_action_name(), action_data);
#endif
            return true;
        }

        // A failed encode leaves no data in the buffer: the buffer was sized
        // before the parcels were written, its bytes after the point of the
        // failure were never written, and a parcelport may still hand it to
        // the transport. Reports the exception being handled, returns the
        // number of parcels encoded (none).
        template <typename Buffer>
        std::size_t encode_failed(Buffer& buffer)
        {
            buffer.data_.clear();
            buffer.chunks_.clear();
            hpx::report_error(std::current_exception());
            return 0;
        }
    }    // namespace detail

    /// Encode one parcel in a single pass, without the preprocessing pass
    /// (see basic_archive::enable_optimistic_save). Returns false if a value
    /// in the parcel needs the preprocessing pass (a managed id_type, a
    /// future or task_group that is not ready): the buffer is then cleared,
    /// and the parcel is not changed. An exception thrown while encoding
    /// the parcel also makes it return false, so that the usual path encodes
    /// the parcel again and handles the failure as it does for any parcel
    /// (encode_parcels). The parcel must have no serialization filter. The archive gets no device
    /// conduit sender: with the conduit's flags (device_conduit_flags), data
    /// the conduit would move, or a large host chunk the conduit isn't ready
    /// for yet, also makes it return false, so that the usual path moves it
    /// or tells the conduit about it. The buffer starts with initial_size
    /// bytes and grows if the parcel needs more.
    HPX_CXX_EXPORT template <typename Buffer>
    bool encode_parcel_optimistic(parcelport& pp, parcel& p, Buffer& buffer,
        int archive_flags, std::size_t initial_size = 512)
    {
        HPX_ASSERT(buffer.data_.empty());

        try
        {
            if (detail::encode_parcel_single_pass(
                    pp, p, buffer, archive_flags, initial_size))
            {
                return true;
            }
        }
        catch (std::exception const& e)
        {
            LPT_(debug).format(
                "encode_parcel_optimistic: {}, encoding again", e.what());
        }
        catch (...)
        {
            LPT_(debug).format("encode_parcel_optimistic: unknown exception, "
                               "encoding again");
        }
        buffer.data_.clear();
        buffer.chunks_.clear();
        return false;
    }

    HPX_CXX_EXPORT template <typename Buffer>
    std::size_t encode_parcels(parcelport& pp, parcel const* ps,
        std::size_t num_parcels, Buffer& buffer, int archive_flags_,
        std::uint64_t max_outbound_size)
    {
        HPX_ASSERT(buffer.data_.empty());

        // collect argument sizes from parcels
        std::size_t arg_size = 0;
        std::size_t parcels_sent = 0;
        std::size_t parcels_size = 1;

        if (num_parcels != static_cast<std::size_t>(-1))
        {
            arg_size = sizeof(std::int64_t);
            parcels_size = num_parcels;
        }

        std::shared_ptr<serialization::detail::device_chunk_transport>
            device_sender;

        // guard against serialization errors
        try
        {
            try
            {
                std::unique_ptr<serialization::binary_filter> const filter(
                    ps[0].get_serialization_filter());

                int archive_flags = archive_flags_;
                if (filter)
                {
                    archive_flags = archive_flags |
                        static_cast<int>(
                            serialization::archive_flags::enable_compression);
                }

                // preallocate data (the message is limited by the size of
                // its parcels including their zero-copy chunks)
                std::size_t parcels_buffer_size = 0;
                std::size_t num_chunks = 0;
                for (/**/; parcels_sent != parcels_size; ++parcels_sent)
                {
                    if (arg_size >= max_outbound_size)
                        break;
                    arg_size += ps[parcels_sent].size();
                    parcels_buffer_size += ps[parcels_sent].buffer_size();
                    num_chunks += ps[parcels_sent].num_chunks();
                }

                // The first pass (preprocess_parcel) has counted the bytes the
                // parcels themselves write into the buffer if large chunks go
                // zero-copy (buffer_size). The buffer is sized to that, plus
                // room for the archive's header and the parcel count, so that
                // save_binary just copies each value instead of resizing the
                // vector by a few bytes for each one (flush trims the room not
                // used). Without zero-copy chunks the data of large chunks
                // goes into the buffer too, and with compression the filtered
                // container manages the size: the buffer is only reserved
                // then.
                bool const presize = !filter &&
                    (archive_flags &
                        static_cast<int>(serialization::archive_flags::
                                disable_data_chunking)) == 0;
                if (presize)
                {
                    buffer.data_.resize(parcels_buffer_size +
                        HPX_PARCEL_SERIALIZATION_OVERHEAD);
                }
                else
                {
                    buffer.data_.reserve(arg_size);
                }
                buffer.chunks_.reserve(num_chunks);

                // a device conduit moves the device memory of the parcels if
                // it reaches their destination (the same for all of them),
                // and their large host chunks if the destination receives
                // them that way
                std::uint32_t const destination =
                    ps[0].destination_locality_id();
                archive_flags = archive_flags |
                    static_cast<int>(
                        detail::device_conduit_flags(pp, destination));

                // mark start of serialization
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                hpx::chrono::high_resolution_timer const timer;
#endif
                {
                    // Serialize the data
                    if (filter)
                    {
                        filter->set_max_length(buffer.data_.capacity());
                    }

                    serialization::output_archive archive(buffer.data_,
                        archive_flags, &buffer.chunks_, filter.get(),
                        pp.get_zero_copy_serialization_threshold());
                    archive.enable_credit_tracking();

                    // the conduit keeps the parcels (and the memory they
                    // refer to) alive until it has sent their data, and the
                    // parcels' write handlers wait for it (call_for_each)
                    if (archive.enable_device_transport())
                    {
                        buffer.conduit_sends_ =
                            std::make_shared<detail::conduit_sends>();
                        detail::attach_device_conduit_sender(archive,
                            destination,
                            std::make_shared<detail::conduit_keep_alive>(
                                std::vector<parcel>(ps, ps + parcels_sent),
                                buffer.conduit_sends_));
                        auto& transport = archive.get_extra_data<
                            serialization::detail::device_transport>();
                        device_sender = transport.transport;
                    }

                    if (num_parcels != static_cast<std::size_t>(-1))
                        archive << parcels_sent;    //-V128

                    // the bytes the archive holds once the parcels are
                    // written (see above)
                    [[maybe_unused]] std::size_t expected_size = 0;
                    if (presize)
                    {
                        expected_size =
                            archive.bytes_written() + parcels_buffer_size;
                        HPX_ASSERT(expected_size <= buffer.data_.size());
                    }

                    for (std::size_t i = 0; i != parcels_sent; ++i)
                    {
#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
                        std::size_t const archive_pos = archive.current_pos();
                        std::int64_t const serialize_time =
                            timer.elapsed_nanoseconds();
#endif
                        LPT_(debug) << ps[i];

                        // The split credits of this parcel: also a parcel
                        // without any returns the credits an earlier parcel
                        // left unused (e.g. of ids written as back-references
                        // to an earlier parcel of this message).
                        auto split_gids = ps[i].move_split_gids();
                        if (!split_gids.empty() ||
                            archive.try_get_extra_data<
                                serialization::detail::preprocess_gid_types>())
                        {
                            auto& credit_data = archive.get_extra_data<
                                serialization::detail::preprocess_gid_types>();
                            credit_data.set_split_gids(HPX_MOVE(split_gids));
                            credit_data.track_taken_gids();
                        }

                        // The keep-alive buffers of this parcel, matched to
                        // its objects by position: they replace those of an
                        // earlier parcel of this message. Objects recorded
                        // before this parcel's start belong to the earlier
                        // parcels.
                        if (auto const& keep_alive = ps[i].keep_alive();
                            !keep_alive.empty() ||
                            archive.try_get_extra_data<
                                serialization::detail::preprocess_keep_alive>())
                        {
                            archive
                                .get_extra_data<serialization::detail::
                                        preprocess_keep_alive>()
                                .set_buffers(
                                    keep_alive, archive.bytes_written());
                        }

                        archive << ps[i];

#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
                        parcelset::data_point action_data;
                        action_data.bytes_ =
                            archive.current_pos() - archive_pos;
                        action_data.serialization_time_ =
                            timer.elapsed_nanoseconds() - serialize_time;
                        action_data.num_parcels_ = 1;
                        pp.add_sent_data(ps[i].get_action_name(), action_data);
#endif
                    }
                    archive.flush();
                    if (auto* credit_data = archive.try_get_extra_data<
                            serialization::detail::preprocess_gid_types>();
                        credit_data != nullptr && credit_data->has_taken_gids())
                    {
                        auto credits =
                            std::make_shared<detail::message_credits>();
                        credits->gids_ = credit_data->move_taken_gids();
                        buffer.message_credits_transferred_ =
                            credits->receiver_may_own_;
                        buffer.message_credits_ = HPX_MOVE(credits);
                    }
                    arg_size = archive.bytes_written();

                    // The first pass has counted at most what the parcels
                    // wrote: it counts each parcel on its own, while an
                    // object that more than one parcel of the message refers
                    // to is written in full only once, the others write a
                    // back-reference to it (flush has trimmed the room that
                    // wasn't used). A device conduit that moved some of their
                    // data writes its descriptors instead, which the first
                    // pass doesn't know about.
                    HPX_ASSERT(!presize || archive.enable_device_transport() ||
                        arg_size <= expected_size);

                    // (with compression the buffer holds less than was
                    // written)
                    HPX_ASSERT(filter || buffer.data_.size() == arg_size);
                }

                // store the time required for serialization
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                buffer.data_point_.serialization_time_ =
                    timer.elapsed_nanoseconds();
#endif
            }
            catch (hpx::exception const& e)
            {
                LPT_(fatal).format(
                    "encode_parcels: caught hpx::exception: {}", e.what());
                return detail::encode_failed(buffer);
            }
            catch (std::system_error const& e)
            {
                LPT_(fatal).format(
                    "encode_parcels: caught std::system_error: {}", e.what());
                return detail::encode_failed(buffer);
            }
#if ASIO_HAS_BOOST_THROW_EXCEPTION != 0
            catch (boost::exception const&)
            {
                LPT_(fatal).format("encode_parcels: caught boost::exception");
                return detail::encode_failed(buffer);
            }
#endif
            catch (std::exception const& e)
            {
                // We have to repackage all exceptions thrown by the
                // serialization library as otherwise we will loose the e.what()
                // description of the problem, due to slicing.
                hpx::throw_with_info(
                    hpx::exception(hpx::error::serialization_error, e.what()));
            }
        }
        catch (...)
        {
            LPT_(fatal).format("encode_parcels: caught unknown exception");
            return detail::encode_failed(buffer);
        }

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        buffer.data_point_.num_parcels_ = parcels_sent;
#endif
#if defined(HPX_HAVE_PARCEL_PROFILING)
        if (parcels_sent != 0)
        {
            buffer.parcel_id_msb_ = ps[0].parcel_id().get_msb();
            buffer.parcel_id_lsb_ = ps[0].parcel_id().get_lsb();
        }
        buffer.num_parcels_ = parcels_sent;
#endif
        detail::encode_finalize(buffer, arg_size);
        if (device_sender != nullptr)
        {
            // The payload and its chunk descriptors are complete. A failed
            // serialization must never leave a device send without a message.
            device_sender->start_sends();
        }

        return parcels_sent;
    }
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

#endif
