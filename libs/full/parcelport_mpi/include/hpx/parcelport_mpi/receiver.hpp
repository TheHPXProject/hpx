//  Copyright (c) 2007-2021 Hartmut Kaiser
//  Copyright (c) 2014-2015 Thomas Heller
//  Copyright (c)      2023 Jiakun Yan
//  Copyright (c)      2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_MPI)
#include <hpx/assert.hpp>
#include <hpx/modules/mpi_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/thread_support.hpp>
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
#include <hpx/modules/timing.hpp>
#endif
#include <hpx/parcelport_mpi/header.hpp>
#include <hpx/parcelport_mpi/receiver_connection.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::mpi {

    template <typename Parcelport>
    struct receiver
    {
        using connection_type = receiver_connection<Parcelport>;
        using connection_ptr = std::shared_ptr<connection_type>;
        using connection_list = std::deque<connection_ptr>;

        explicit receiver(Parcelport& pp) noexcept
          : pp_(pp)
        {
        }

        void run() noexcept
        {
            std::size_t num_slots = pp_.get_max_header_receives();
            if (num_slots == 0)
            {
                constexpr std::size_t min_header_receives = 16;
                constexpr std::size_t max_header_receives = 64;

                int const env_size = util::mpi_environment::size();
                std::size_t const size =
                    env_size > 0 ? static_cast<std::size_t>(env_size) : 1;
                num_slots = (std::min) (max_header_receives,
                    (std::max) (min_header_receives, size * 2));
            }

            std::size_t const buf_size = header::get_max_header_size(
                pp_.get_zero_copy_serialization_threshold());

            hdr_buf_size_ = buf_size;
            hdr_requests_.assign(num_slots, MPI_REQUEST_NULL);
            header_buffers_.resize(num_slots);
            for (auto& buf : header_buffers_)
            {
                buf.resize(buf_size);
            }

            constexpr std::size_t initial_spare_buffers = 8;
            constexpr std::size_t max_spare_buffers = 32;
            {
                std::unique_lock fl(free_buffers_mtx_);
                free_header_buffers_.reserve(max_spare_buffers);
                free_header_buffers_.resize(initial_spare_buffers);
                for (auto& buf : free_header_buffers_)
                {
                    buf.resize(buf_size);
                }
            }

            posted_ring_.resize(num_slots);
            ring_head_ = 0;
            head_miss_count_ = 0;
            head_stalled_ = false;

            util::mpi_environment::scoped_lock l;
            for (std::size_t i = 0; i < num_slots; ++i)
            {
                post_header(l, i);
                posted_ring_[i] = i;
            }
            hdr_posted_ = true;
        }

        void stop() noexcept
        {
            // Cancel the permanently re-posted wildcard header receives.
            // Leaving them pending would let MPI_Finalize run with active
            // requests on the communicator, which the MPI standard does not
            // allow and which leaves live receive state for the MPI library
            // to trip over during teardown. Errors are ignored: this runs
            // directly before MPI is finalized anyway.
            int is_finalized = 0;
            MPI_Finalized(&is_finalized);
            if (is_finalized)
            {
                return;
            }

            // Serialize against any late header polling. accept_locked()
            // and its re-post of the header receive run under headers_mtx_,
            // so holding it here gives stop() exclusive ownership of
            // hdr_requests_ and hdr_posted_ in all MPI threading modes (the
            // mpi_environment lock alone is a no-op for multithreaded MPI).
            // Lock order matches accept(): headers_mtx_ first, then the
            // MPI serialization lock.
            std::unique_lock const header_lock(headers_mtx_);

            util::mpi_environment::scoped_lock l;
            if (hdr_posted_)
            {
                hdr_posted_ = false;
                for (auto& req : hdr_requests_)
                {
                    if (req != MPI_REQUEST_NULL)
                    {
                        MPI_Cancel(&req);
                        MPI_Wait(&req, MPI_STATUS_IGNORE);
                        req = MPI_REQUEST_NULL;
                    }
                }
                posted_ring_.clear();
                ring_head_ = 0;
                head_stalled_ = false;
            }
        }

        bool background_work(bool exhaustive = false) noexcept
        {
            // We first try to accept a new header. Piggybacked single-buffer
            // parcels decode directly without allocating a receiver_connection.
            connection_ptr connection;
            if (accept_or_dispatch(connection, exhaustive))
            {
                if (connection)
                {
                    receive_messages(HPX_MOVE(connection));
                }
                return true;
            }

            // If we don't have a new connection, try to handle one of the
            // already accepted ones.
            {
                std::unique_lock const l(connections_mtx_, std::try_to_lock);
                if (l.owns_lock() && !connections_.empty())
                {
                    connection = HPX_MOVE(connections_.front());
                    connections_.pop_front();
                }
            }

            if (connection)
            {
                receive_messages(HPX_MOVE(connection));
                return true;
            }

            return false;
        }

        // Exhaustive header/connection drain used during parcelport shutdown
        // so do_stop() never exits while any non-head receive slot has already
        // completed.
        bool drain_work() noexcept
        {
            return background_work(true);
        }

        void receive_messages(connection_ptr connection) noexcept
        {
            if (!connection->receive())
            {
                std::unique_lock const l(connections_mtx_);
                connections_.push_back(HPX_MOVE(connection));
            }
        }

        bool accept_or_dispatch(
            connection_ptr& out_conn, bool exhaustive = false) noexcept
        {
            std::unique_lock l(headers_mtx_, std::try_to_lock);
            if (l.owns_lock())
            {
                return accept_locked(l, out_conn, exhaustive);
            }
            return false;
        }

        template <typename Lock>
        bool accept_locked(
            Lock& header_lock, connection_ptr& out_conn, bool exhaustive)
        {
            HPX_ASSERT_OWNS_LOCK(header_lock);

            if (hdr_requests_.empty() || posted_ring_.empty())
            {
                return false;
            }

            util::mpi_environment::scoped_try_lock l;

            // Caller failing to hold lock 'header_lock' before calling function
#if defined(HPX_MSVC)
#pragma warning(push)
#pragma warning(disable : 26110)
#endif

            if (l.locked)
            {
                int index = MPI_UNDEFINED;
                MPI_Status status;
                bool hit_head = false;

                // MPI matches identical posted wildcard receives (MPI_ANY_SOURCE,
                // tag 0) in FIFO order. Test the oldest posted slot in O(1) first;
                // fall back to MPI_Testany every 8th miss (or unconditionally
                // while a non-head completion has proved the head is stalled, or
                // during exhaustive shutdown drain).
                // Multiple wildcard receives may still complete out-of-order with
                // respect to their sending order: HPX parcels are independent,
                // asynchronous messages carrying a distinct sender-allocated tag
                // and self-contained metadata.
                std::size_t const nslots = posted_ring_.size();
                std::size_t const head_idx = posted_ring_[ring_head_];
                if ((exhaustive || head_stalled_) && nslots > 1)
                {
                    if (request_any_done_locked(
                            l, hdr_requests_, index, &status))
                    {
                        if (static_cast<std::size_t>(index) == head_idx)
                        {
                            hit_head = true;
                            head_stalled_ = false;
                            head_miss_count_ = 0;
                        }
                    }
                    else
                    {
                        head_stalled_ = false;
                        head_miss_count_ = 0;
                    }
                }
                else if (request_done_locked(
                             l, hdr_requests_[head_idx], &status))
                {
                    index = static_cast<int>(head_idx);
                    head_miss_count_ = 0;
                    hit_head = true;
                }
                else if ((++head_miss_count_ & 7U) == 0 && nslots > 1 &&
                    request_any_done_locked(l, hdr_requests_, index, &status))
                {
                    if (static_cast<std::size_t>(index) == head_idx)
                    {
                        hit_head = true;
                        head_miss_count_ = 0;
                    }
                    else
                    {
                        // Non-head slot completed while head is still pending:
                        // stay on MPI_Testany until head completes or queue
                        // drains so no completed messages stall behind head.
                        head_stalled_ = true;
                    }
                }

                if (index != MPI_UNDEFINED)
                {
                    auto const uidx = static_cast<std::size_t>(index);
                    // Maintain exact FIFO posting order in posted_ring_: on
                    // the common head hit, advancing ring_head_ by 1 moves
                    // head_idx to the tail in O(1) with zero element shifts.
                    if (hit_head)
                    {
                        ring_head_ =
                            (ring_head_ + 1 == nslots) ? 0 : ring_head_ + 1;
                    }
                    else
                    {
                        std::size_t pos = ring_head_;
                        for (std::size_t k = 0; k < nslots; ++k)
                        {
                            if (posted_ring_[pos] == uidx)
                            {
                                for (std::size_t j = k; j + 1 < nslots; ++j)
                                {
                                    std::size_t const cur =
                                        (ring_head_ + j) % nslots;
                                    std::size_t const nxt =
                                        (ring_head_ + j + 1) % nslots;
                                    posted_ring_[cur] = posted_ring_[nxt];
                                }
                                std::size_t const tail =
                                    (ring_head_ + nslots - 1) % nslots;
                                posted_ring_[tail] = uidx;
                                break;
                            }
                            pos = (pos + 1 == nslots) ? 0 : pos + 1;
                        }
                    }

#if defined(HPX_DEBUG)
                    int recv_size = 0;
                    int const count_ret =
                        MPI_Get_count(&status, MPI_BYTE, &recv_size);
                    util::mpi_environment::check_mpi_error(
                        l, HPX_CURRENT_SOURCE_LOCATION(), count_ret);

                    HPX_ASSERT(recv_size > 0 &&
                        static_cast<std::size_t>(recv_size) <=
                            header_buffers_[uidx].size());
#endif

                    header hdr(header_buffers_[uidx].data());
                    hdr.assert_valid();

                    // Zero-copy, zero-allocation fast path for piggybacked
                    // parcels with no zero-copy chunks: swap out the header
                    // buffer, repost immediately, release all locks, and decode
                    // directly from the swapped buffer.
                    if (hdr.piggy_back_flag_data() &&
                        hdr.num_zero_copy_chunks() == 0)
                    {
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                        hpx::chrono::high_resolution_timer timer;
                        std::int64_t const t0 = timer.elapsed_nanoseconds();
#endif
                        std::vector<char> owned_buf = take_spare_buffer();
                        owned_buf.swap(header_buffers_[uidx]);

                        post_header(l, uidx);

                        l.unlock();
                        header_lock.unlock();

                        header owned_hdr(owned_buf.data());
#if defined(HPX_HAVE_PARCEL_PROFILING)
                        HPX_ASSERT(owned_hdr.num_parcels() != 0);
#endif
                        std::size_t const data_bytes =
                            owned_hdr.numbytes_nonzero_copy();
                        char* const piggy_ptr = owned_hdr.piggy_back_data();

                        struct piggyback_view
                        {
                            using value_type = char;
                            using iterator = char const*;
                            using const_iterator = char const*;
                            using allocator_type = std::allocator<char>;
                            char const* ptr_ = nullptr;
                            std::size_t size_ = 0;
                            char const* data() const noexcept
                            {
                                return ptr_;
                            }
                            std::size_t size() const noexcept
                            {
                                return size_;
                            }
                            char const* begin() const noexcept
                            {
                                return ptr_;
                            }
                            char const* end() const noexcept
                            {
                                return ptr_ + size_;
                            }
                            char const& operator[](std::size_t i) const noexcept
                            {
                                return ptr_[i];
                            }
                        };
                        parcel_buffer<piggyback_view> pbuf(
                            piggyback_view{piggy_ptr, data_bytes});
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                        pbuf.data_point_.bytes_ =
                            static_cast<std::size_t>(owned_hdr.numbytes());
                        pbuf.data_point_.time_ =
                            timer.elapsed_nanoseconds() - t0;
#endif
                        auto deferred = decode_parcels(pp_, HPX_MOVE(pbuf));
                        return_spare_buffer(HPX_MOVE(owned_buf));
                        handle_received_parcels(HPX_MOVE(deferred));
                        return true;
                    }

                    // the connection copies what it needs out of the header
                    // buffer, which can then take the next header
                    auto connection = std::make_shared<connection_type>(
                        status.MPI_SOURCE, header_buffers_[uidx].data(), pp_);

                    post_header(l, uidx);

                    l.unlock();
                    header_lock.unlock();

                    out_conn = HPX_MOVE(connection);
                    return true;
                }
            }

#if defined(HPX_MSVC)
#pragma warning(pop)
#endif

            return false;
        }

        // Non-blocking try_to_lock avoids nested spinlock suspension and
        // HPX_WITH_VERIFY_LOCKS violations while headers_mtx_ is held.
        std::vector<char> take_spare_buffer()
        {
            {
                std::unique_lock fl(free_buffers_mtx_, std::try_to_lock);
                if (fl.owns_lock() && !free_header_buffers_.empty())
                {
                    std::vector<char> buf =
                        HPX_MOVE(free_header_buffers_.back());
                    free_header_buffers_.pop_back();
                    return buf;
                }
            }
            return std::vector<char>(hdr_buf_size_);
        }

        void return_spare_buffer(std::vector<char>&& buf) noexcept
        {
            constexpr std::size_t max_spare_buffers = 32;
            std::unique_lock fl(free_buffers_mtx_);
            if (free_header_buffers_.size() < max_spare_buffers)
            {
                free_header_buffers_.push_back(HPX_MOVE(buf));
            }
        }

        template <typename Lock>
        void post_header([[maybe_unused]] Lock& l, std::size_t idx) noexcept
        {
            HPX_ASSERT_OWNS_LOCK(l);
            HPX_ASSERT(idx < hdr_requests_.size());
            int const ret = MPI_Irecv(header_buffers_[idx].data(),
                static_cast<int>(header_buffers_[idx].size()), MPI_BYTE,
                MPI_ANY_SOURCE, 0, util::mpi_environment::communicator(),
                &hdr_requests_[idx]);
            util::mpi_environment::check_mpi_error(
                l, HPX_CURRENT_SOURCE_LOCATION(), ret);
        }

        Parcelport& pp_;

        alignas(threads::get_destructive_interference_size()) hpx::spinlock
            headers_mtx_;
        std::vector<MPI_Request> hdr_requests_;
        bool hdr_posted_ = false;
        std::size_t hdr_buf_size_ = 0;
        std::vector<std::vector<char>> header_buffers_;
        std::vector<std::size_t> posted_ring_;
        std::size_t ring_head_ = 0;
        std::uint32_t head_miss_count_ = 0;
        bool head_stalled_ = false;

        alignas(threads::get_destructive_interference_size()) hpx::spinlock
            free_buffers_mtx_;
        std::vector<std::vector<char>> free_header_buffers_;

        alignas(threads::get_destructive_interference_size()) hpx::spinlock
            connections_mtx_;
        connection_list connections_;

        template <typename Lock>
        static bool request_done_locked(
            Lock& l, MPI_Request& r, MPI_Status* status) noexcept
        {
            HPX_ASSERT_OWNS_LOCK(l);

            int completed = 0;
            int const ret = MPI_Test(&r, &completed, status);
            util::mpi_environment::check_mpi_error(
                l, HPX_CURRENT_SOURCE_LOCATION(), ret);

            return completed ? true : false;
        }

        template <typename Lock>
        static bool request_any_done_locked(Lock& l,
            std::vector<MPI_Request>& requests, int& index,
            MPI_Status* status) noexcept
        {
            HPX_ASSERT_OWNS_LOCK(l);

            int completed = 0;
            int const ret = MPI_Testany(static_cast<int>(requests.size()),
                requests.data(), &index, &completed, status);
            util::mpi_environment::check_mpi_error(
                l, HPX_CURRENT_SOURCE_LOCATION(), ret);

            return completed && index != MPI_UNDEFINED;
        }
    };
}    // namespace hpx::parcelset::policies::mpi

#endif
