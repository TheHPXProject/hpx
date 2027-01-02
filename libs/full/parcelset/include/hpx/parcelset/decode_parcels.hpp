//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2014-2021 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/timing.hpp>

#if defined(HPX_DEBUG)
#include <hpx/parcelset/detail/startup_failure_injection.hpp>
#endif

#include <hpx/modules/components_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/parcelset/detail/held_parcels.hpp>
#include <hpx/parcelset/device_conduit.hpp>
#include <hpx/parcelset/reschedule_send.hpp>

#if ASIO_HAS_BOOST_THROW_EXCEPTION != 0
#include <boost/exception/exception.hpp>
#endif

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <system_error>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Buffer>
    std::vector<serialization::serialization_chunk> decode_chunks(
        Buffer& buffer)
    {
        using transmission_chunk_type =
            typename Buffer::transmission_chunk_type;

        std::vector<serialization::serialization_chunk> chunks;

        auto num_zero_copy_chunks = static_cast<std::size_t>(
            static_cast<std::uint32_t>(buffer.num_chunks_.first));

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        HPX_ASSERT(num_zero_copy_chunks == buffer.chunks_.size());
        parcelset::data_point& data = buffer.data_point_;
        data.num_zchunks_ += buffer.chunks_.size();
        data.num_zchunks_per_msg_max_ =
            (std::max) (data.num_zchunks_per_msg_max_,
                static_cast<std::int64_t>(buffer.chunks_.size()));
        for (auto& chunk : buffer.chunks_)
        {
            data.size_zchunks_total_ += chunk.size();
            data.size_zchunks_max_ = (std::max) (data.size_zchunks_max_,
                static_cast<std::int64_t>(chunk.size()));
        }
#endif

        if (num_zero_copy_chunks != 0)
        {
            // decode chunk information
            auto const num_non_zero_copy_chunks = static_cast<std::size_t>(
                static_cast<std::uint32_t>(buffer.num_chunks_.second));

            chunks.resize(num_zero_copy_chunks + num_non_zero_copy_chunks);

            // place the zero-copy chunks at their spots first
            for (std::size_t i = 0; i != num_zero_copy_chunks; ++i)
            {
                transmission_chunk_type& c = buffer.transmission_chunks_[i];
                auto const first = static_cast<std::size_t>(
                    static_cast<std::uint64_t>(c.first));
                auto second = static_cast<std::size_t>(
                    static_cast<std::uint64_t>(c.second));

                HPX_ASSERT(buffer.chunks_[i].size() == second);

                // first comes from the sending side
                if (first >= chunks.size())
                {
                    HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                        "hpx::parcelset::decode_chunks",
                        "zero-copy chunk index {} is out of range for {} "
                        "chunks",
                        first, chunks.size());
                }

                chunks[first] = serialization::create_pointer_chunk(
                    buffer.chunks_[i].data(), second);
            }

            // append non-zero-copy chunks as needed
            std::size_t index = 0;
            for (std::size_t i = num_zero_copy_chunks;
                i != num_zero_copy_chunks + num_non_zero_copy_chunks; ++i)
            {
                transmission_chunk_type& c = buffer.transmission_chunks_[i];
                auto const first = static_cast<std::size_t>(
                    static_cast<std::uint64_t>(c.first));
                auto const second = static_cast<std::size_t>(
                    static_cast<std::uint64_t>(c.second));

                // find next free entry
                while (chunks[index].size_ != 0)
                {
                    ++index;
                }

                // place the index based chunk at the right spot
                chunks[index] =
                    serialization::create_index_chunk(first, second);
                ++index;
            }

#if defined(HPX_DEBUG)
            // make sure that all spots have been populated
            for (std::size_t i = 0;
                i != num_zero_copy_chunks + num_non_zero_copy_chunks; ++i)
            {
                HPX_ASSERT(chunks[i].size_ != 0);
            }
#endif
        }

        return chunks;
    }

    HPX_CXX_EXPORT template <typename Buffer>
    std::vector<serialization::serialization_chunk> decode_chunks_zero_copy(
        Buffer& buffer)
    {
        using transmission_chunk_type =
            typename Buffer::transmission_chunk_type;

        std::vector<serialization::serialization_chunk> chunks;

        auto num_zero_copy_chunks = static_cast<std::size_t>(
            static_cast<std::uint32_t>(buffer.num_chunks_.first));

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        HPX_ASSERT(num_zero_copy_chunks == buffer.chunks_.size());
        parcelset::data_point& data = buffer.data_point_;
        data.num_zchunks_ += buffer.chunks_.size();
        data.num_zchunks_per_msg_max_ =
            (std::max) (data.num_zchunks_per_msg_max_,
                static_cast<std::int64_t>(buffer.chunks_.size()));
        for (auto& chunk : buffer.chunks_)
        {
            data.size_zchunks_total_ += chunk.size();
            data.size_zchunks_max_ = (std::max) (data.size_zchunks_max_,
                static_cast<std::int64_t>(chunk.size()));
        }
#endif

        if (num_zero_copy_chunks != 0)
        {
            // decode chunk information
            auto const num_non_zero_copy_chunks = static_cast<std::size_t>(
                static_cast<std::uint32_t>(buffer.num_chunks_.second));

            chunks.resize(num_zero_copy_chunks + num_non_zero_copy_chunks);

            // zero-copy chunks come first
            HPX_ASSERT(buffer.chunks_.size() == num_zero_copy_chunks);
            for (std::size_t i = 0; i != num_zero_copy_chunks; ++i)
            {
                transmission_chunk_type& c = buffer.transmission_chunks_[i];
                auto const first = static_cast<std::size_t>(
                    static_cast<std::uint64_t>(c.first));
                [[maybe_unused]] auto second = static_cast<std::size_t>(
                    static_cast<std::uint64_t>(c.second));

                HPX_ASSERT(buffer.chunks_[i].size_ == second);

                // first comes from the sending side
                if (first >= chunks.size())
                {
                    HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                        "hpx::parcelset::decode_chunks_zero_copy",
                        "zero-copy chunk index {} is out of range for {} "
                        "chunks",
                        first, chunks.size());
                }

                chunks[first] = buffer.chunks_[i];
            }

            // append non-zero-copy chunks as needed
            std::size_t index = 0;
            for (std::size_t i = num_zero_copy_chunks;
                i != num_zero_copy_chunks + num_non_zero_copy_chunks; ++i)
            {
                transmission_chunk_type& c = buffer.transmission_chunks_[i];
                auto const first = static_cast<std::size_t>(
                    static_cast<std::uint64_t>(c.first));
                auto const second = static_cast<std::size_t>(
                    static_cast<std::uint64_t>(c.second));

                // find next free entry
                while (chunks[index].size_ != 0)
                {
                    ++index;
                }

                // place the index based chunk at the right spot
                chunks[index] =
                    serialization::create_index_chunk(first, second);
                ++index;
            }

#if defined(HPX_DEBUG)
            // make sure that all spots have been populated
            for (std::size_t i = 0;
                i != num_zero_copy_chunks + num_non_zero_copy_chunks; ++i)
            {
                HPX_ASSERT(chunks[i].size_ != 0);
            }
#endif
        }

        return chunks;
    }

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        // Parcels are received on the threads of the parcelport, which may
        // still run after the worker threads have stopped. No new threads are
        // created then, so the remaining parcels can't be handled anymore.
        // Only a shutdown is expected here, anything else is a real error.
        HPX_CXX_EXPORT inline void rethrow_unless_stopping()
        {
            if (!hpx::is_stopped_or_shutting_down())
                throw;
        }

        HPX_CXX_EXPORT inline void schedule_received_parcel(
            parcelset::parcel&& p, std::size_t num_thread)
        {
            // the action may need a thread of its own, which can't be
            // created before the thread manager runs (see held_parcels.hpp)
            if (hold_received_parcel(p, num_thread))
            {
                return;
            }

            if (p.schedule_action(num_thread))
            {
                // route this parcel as the object was migrated
                route_migrated_parcel(HPX_MOVE(p));
            }
        }

        // Schedules the parcel once its arguments are complete: right away,
        // or after the steps its de-serialization deferred until the
        // zero-copy chunk data had arrived (e.g. copies to device memory)
        // have finished, from the thread that finished the last of them.
        HPX_CXX_EXPORT inline void schedule_received_parcel_when_complete(
            parcelset::parcel&& p, std::size_t num_thread)
        {
            parcelset::parcel const handle = p;
            handle.on_receive_complete([p = HPX_MOVE(p), num_thread]() mutable {
                try
                {
                    schedule_received_parcel(HPX_MOVE(p), num_thread);
                }
                catch (hpx::exception const&)
                {
                    rethrow_unless_stopping();
                }
            });
        }
    }    // namespace detail

    HPX_CXX_EXPORT inline void handle_received_parcels(
        std::vector<parcelset::parcel>&& deferred_parcels,
        std::size_t num_thread = -1)
    {
        if (HPX_LIKELY(deferred_parcels.empty()))
        {
            return;
        }

        try
        {
            // Before the thread manager runs, no threads can be created to
            // schedule the parcels on: they are scheduled on this thread
            // instead, which runs direct actions right away and holds the
            // others until the thread manager runs (see held_parcels.hpp).
            if (detail::holds_received_parcels())
            {
                for (parcelset::parcel& p : deferred_parcels)
                {
                    LPT_(debug).format(
                        "handle_received_parcels: received early: {}",
                        p.parcel_id());

                    detail::schedule_received_parcel_when_complete(
                        HPX_MOVE(p), num_thread);
                }
                return;
            }

            for (std::size_t i = 1; i != deferred_parcels.size(); ++i)
            {
                LPT_(debug).format("handle_received_parcels: received: {}",
                    deferred_parcels[i].parcel_id());

                auto f = [num_thread](parcelset::parcel&& p) {
                    detail::schedule_received_parcel_when_complete(
                        HPX_MOVE(p), num_thread);
                };

                // schedule all but the first parcel on a new thread.
                hpx::threads::thread_init_data init_data(
                    hpx::threads::make_thread_function_nullary(
                        HPX_MOVE(f), HPX_MOVE(deferred_parcels[i])),
                    "schedule_parcel", threads::thread_priority::boost,
                    threads::thread_schedule_hint(
                        static_cast<std::int16_t>(num_thread)),
                    threads::thread_stacksize::default_,
                    threads::thread_schedule_state::pending, true);
                hpx::threads::register_thread(init_data);
            }

            // If we are the first deferred parcel, we don't need to spin
            // up a new thread...
            LPT_(debug).format("handle_received_parcels: received: {}",
                deferred_parcels[0].parcel_id());

            detail::schedule_received_parcel_when_complete(
                HPX_MOVE(deferred_parcels[0]), num_thread);
        }
        catch (hpx::exception const&)
        {
            detail::rethrow_unless_stopping();
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_message_with_chunks(
        serialization::input_archive& archive, [[maybe_unused]] Parcelport& pp,
        [[maybe_unused]] Buffer& buffer, std::size_t parcel_count,
        std::size_t num_thread = -1)
    {
        bool const allow_zero_copy_receive =
            archive.try_get_extra_data<
                serialization::detail::allow_zero_copy_receive>() != nullptr;

        // the parcels are scheduled once their data is complete: after the
        // zero-copy chunks and the device chunks a conduit moves have arrived
        bool const deferred_data =
            allow_zero_copy_receive || archive.enable_device_transport();

        // protect from unhandled exceptions bubbling up
        try
        {
            try
            {
#if defined(HPX_DEBUG)
                if (detail::inject_decode_error_should_fire(parcel_count))
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "decode_message_with_chunks",
                        "injected startup decode error "
                        "(hpx.startup.inject_decode_error)");
                }
#endif
                // the conduit receiving the device memory the sender moves
                // through its counterpart
                detail::attach_device_conduit_receiver(archive);

                // mark start of serialization
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                hpx::chrono::high_resolution_timer const timer;
                std::int64_t overall_add_parcel_time = 0;
                parcelset::data_point& data = buffer.data_point_;
#endif
                std::vector<parcelset::parcel> deferred_parcels;

                // De-serialize the parcel data
                if (parcel_count == 0)
                {
                    archive >> parcel_count;    //-V128
                }

                for (std::size_t i = 0; i != parcel_count; ++i)
                {
                    bool deferred_schedule = parcel_count > 1;

#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
                    std::size_t const archive_pos = archive.current_pos();
                    std::int64_t const serialize_time =
                        timer.elapsed_nanoseconds();
                    char const* action_name = nullptr;
                    char const** const want_action_name = &action_name;
#else
                    char const** const want_action_name = nullptr;
#endif
                    // de-serialize parcel and add it to incoming parcel
                    // queue; p holds the parcel only if its action wasn't
                    // scheduled
                    parcelset::parcel p;

                    // deferred_schedule will be set to false if the action to
                    // be loaded is a non direct action. If we only got one
                    // parcel to decode, deferred_schedule will be preset to
                    // false and the direct action will be called directly
                    bool const migrated = p.load_schedule(archive, num_thread,
                        deferred_schedule, want_action_name);

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                    std::int64_t const add_parcel_time =
                        timer.elapsed_nanoseconds();
#endif

#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
                    parcelset::data_point action_data;
                    action_data.bytes_ = archive.current_pos() - archive_pos;
                    action_data.serialization_time_ =
                        add_parcel_time - serialize_time;
                    action_data.num_parcels_ = 1;
                    pp.add_received_data(action_name, action_data);
#endif
                    if (migrated && !deferred_data)
                    {
                        // route parcels to migrated targets, but only if their
                        // data is complete
                        route_migrated_parcel(HPX_MOVE(p));
                    }
                    else if (deferred_schedule || deferred_data)
                    {
                        // store parcel if needed; the vector is allocated
                        // only once a parcel is kept, for the parcels left
                        if (deferred_parcels.empty())
                        {
                            deferred_parcels.reserve(parcel_count - i);
                        }
                        deferred_parcels.emplace_back(HPX_MOVE(p));
                    }

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                    // be sure not to measure add_parcel as serialization time
                    overall_add_parcel_time +=
                        timer.elapsed_nanoseconds() - add_parcel_time;
#endif
                }

                // complete received data with parcel count
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                data.num_parcels_ = parcel_count;
                data.raw_bytes_ = archive.bytes_read();

                // store the time required for serialization
                data.serialization_time_ =
                    timer.elapsed_nanoseconds() - overall_add_parcel_time;
                // Zero-copy receives are counted after their chunks arrive.
                if (!allow_zero_copy_receive)
                {
                    pp.add_received_data(data);
                }
#endif
                return deferred_parcels;
            }
            catch (hpx::exception const& e)
            {
                // A single parcel is scheduled while it is decoded (see
                // load_schedule), on a thread of the parcelport, which may
                // still run after the worker threads have stopped. No new
                // threads are created then, and the parcel can't be handled
                // anymore. As in handle_received_parcels, only a shutdown is
                // expected here; reporting it would stop the runtime again
                // from this thread.
                if (hpx::is_stopped_or_shutting_down())
                {
                    LPT_(debug).format(
                        "decode_message: dropped a parcel received while "
                        "the runtime is stopping: {}",
                        e.what());
                    return {};
                }

                LPT_(error).format(
                    "decode_message: caught hpx::exception: {}", e.what());
                hpx::report_error(std::current_exception());
#if defined(HPX_DEBUG)
                detail::injection_report_returned();
#endif
            }
            catch (std::system_error const& e)
            {
                LPT_(error).format(
                    "decode_message: caught std::system_error: {}", e.what());
                hpx::report_error(std::current_exception());
            }
#if ASIO_HAS_BOOST_THROW_EXCEPTION != 0
            catch (boost::exception const&)
            {
                LPT_(error).format("decode_message: caught boost::exception.");
                hpx::report_error(std::current_exception());
            }
#endif
            catch (std::exception const& e)
            {
                // We have to repackage all exceptions thrown by the
                // serialization library as otherwise we will loose the
                // e.what() description of the problem, due to slicing.
                hpx::throw_with_info(
                    hpx::exception(hpx::error::serialization_error, e.what()));
            }
        }
        catch (...)
        {
            LPT_(error).format("decode_message: caught unknown exception.");
            hpx::report_error(std::current_exception());
        }

        return {};
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_message_with_chunks(
        [[maybe_unused]] Parcelport& pp, Buffer buffer,
        std::size_t parcel_count,
        std::vector<serialization::serialization_chunk>& chunks,
        std::size_t num_thread = -1)
    {
        auto const inbound_data_size = static_cast<std::size_t>(
            static_cast<std::uint64_t>(buffer.data_size_));
        serialization::input_archive archive(
            buffer.data_, inbound_data_size, &chunks);

        return decode_message_with_chunks(
            archive, pp, buffer, parcel_count, num_thread);
    }

    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_message(Parcelport& pp, Buffer buffer,
        std::size_t parcel_count, std::size_t num_thread = -1)
    {
        std::vector<serialization::serialization_chunk> chunks(
            decode_chunks(buffer));
        return decode_message_with_chunks(
            pp, HPX_MOVE(buffer), parcel_count, chunks, num_thread);
    }

    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_parcel(
        Parcelport& parcelport, Buffer buffer, std::size_t num_thread = -1)
    {
        return decode_message(parcelport, HPX_MOVE(buffer), 1, num_thread);
    }

    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_parcels(
        Parcelport& parcelport, Buffer buffer, std::size_t num_thread = -1)
    {
        return decode_message(parcelport, HPX_MOVE(buffer), 0, num_thread);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_message_with_chunks_zero_copy(
        [[maybe_unused]] Parcelport& pp, Buffer& buffer,
        std::size_t parcel_count,
        std::vector<serialization::serialization_chunk>& chunks,
        std::size_t num_thread = -1)
    {
        auto const inbound_data_size = static_cast<std::size_t>(
            static_cast<std::uint64_t>(buffer.data_size_));
        serialization::input_archive archive(
            buffer.data_, inbound_data_size, &chunks);

        // tag the archive to allow for zero-copy receive operations
        archive
            .get_extra_data<serialization::detail::allow_zero_copy_receive>();

        // and for receiving zero-copy chunks into device memory directly
        if (pp.receives_device_memory())
        {
            archive
                .get_extra_data<serialization::detail::allow_device_receive>();
        }

        return decode_message_with_chunks(
            archive, pp, buffer, parcel_count, num_thread);
    }

    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_message_zero_copy(Parcelport& pp,
        Buffer& buffer, std::size_t parcel_count, std::size_t num_thread = -1)
    {
        std::vector<serialization::serialization_chunk> chunks(
            decode_chunks_zero_copy(buffer));

        std::vector<parcelset::parcel> parcels =
            decode_message_with_chunks_zero_copy(
                pp, buffer, parcel_count, chunks, num_thread);

        // load_binary_chunk() stores receive addresses inside the parcels
        // being decoded. A failed decode (or a drop during shutdown) destroys
        // those parcels and returns none, so any address recorded before the
        // failure now dangles. Clear them before the parcelport receives the
        // chunk bytes.
        if (parcels.empty())
        {
            for (serialization::serialization_chunk& chunk : chunks)
            {
                if (chunk.type_ ==
                        serialization::chunk_type::chunk_type_pointer ||
                    chunk.type_ ==
                        serialization::chunk_type::chunk_type_const_pointer)
                {
                    chunk = serialization::create_pointer_chunk(
                        nullptr, chunk.size(), chunk.memory_);
                }
            }
        }

        buffer.chunks_ = HPX_MOVE(chunks);
        return parcels;
    }

    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_parcel_zero_copy(
        Parcelport& parcelport, Buffer& buffer, std::size_t num_thread = -1)
    {
        return decode_message_zero_copy(parcelport, buffer, 1, num_thread);
    }

    HPX_CXX_EXPORT template <typename Parcelport, typename Buffer>
    std::vector<parcelset::parcel> decode_parcels_zero_copy(
        Parcelport& parcelport, Buffer& buffer, std::size_t num_thread = -1)
    {
        return decode_message_zero_copy(parcelport, buffer, 0, num_thread);
    }

    // After a failed zero-copy decode the published chunk addresses are
    // null. Point each zero-copy chunk at a scratch buffer so the
    // parcelport can still receive the remaining bytes and drop the
    // message.
    HPX_CXX_EXPORT template <typename Buffer, typename ChunkBuffers>
    void prepare_zero_copy_scratch_buffers(
        Buffer& buffer, ChunkBuffers& chunk_buffers)
    {
        auto const num_zero_copy_chunks =
            static_cast<std::size_t>(buffer.num_chunks_.first);
        chunk_buffers.clear();
        chunk_buffers.resize(num_zero_copy_chunks);
        std::size_t zc = 0;
        for (serialization::serialization_chunk& c : buffer.chunks_)
        {
            if (c.type_ == serialization::chunk_type::chunk_type_index)
            {
                continue;
            }
            auto const chunk_size = static_cast<std::size_t>(
                buffer.transmission_chunks_[zc].second);
            chunk_buffers[zc].resize(chunk_size);
            c = serialization::create_pointer_chunk(
                chunk_buffers[zc].data(), chunk_size);
            ++zc;
        }
    }
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

#endif
