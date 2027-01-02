//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/runtime_local.hpp>
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
#include <hpx/modules/timing.hpp>
#endif
#include <hpx/parcelport_mailbox/message_page.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#endif
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::mailbox {

    // Receives one message. Policy describes the parcelport, see docs/index.rst
    // of this module.
    template <typename Policy, typename Parcelport>
    struct receiver_connection
    {
    private:
        using mailbox_type = typename Policy::mailbox_type;

        enum class connection_state : std::uint8_t
        {
            initialized = 1,
            collecting = 2,
            decoded = 3,
            // A consumed page failed validation.  The remaining pages of the
            // (discarded) message are skipped so the stream realigns at the
            // next message boundary.
            draining_malformed = 4,
            // Terminal: the connection produced no usable parcel.  Distinct
            // from 'decoded' so the caller knows a transfer was lost.
            failed = 5,
            // The last page of the message has been consumed, but returning
            // its credit to the sender has not completed yet.  The
            // connection re-queues here until it has, keeping the
            // source single-flighted, then moves on to the terminal state
            // recorded in post_credit_state_ ('decoded' on success, 'failed'
            // after a malformed drain).
            reaping_credit = 6
        };

        using buffer_type = parcel_buffer<>;

    public:
        receiver_connection(int src, mailbox_type& mailboxes, Parcelport* pp)
          : state_(connection_state::initialized)
          , src_(src)
          , mailboxes_(mailboxes)
          , pp_(pp)
          , expected_chunks_(0)
          , received_chunks_(0)
        {
        }

        constexpr int src() const noexcept
        {
            return src_;
        }

        // True if the message was lost. Valid once receive() returned true.
        constexpr bool failed() const noexcept
        {
            return state_ == connection_state::failed;
        }

        // The received message, with its zero-copy chunks unless they went
        // straight into the parcels. Valid after receive() returned true, until
        // dispatch_received() is called.
        buffer_type const& message() const noexcept
        {
            return buffer_;
        }

        // Receive what has arrived. Returns true once the message is complete
        // (or lost), false if this has to be called again.
        bool receive() noexcept
        {
            // A transport may return the credits for the pages consumed here
            // lazily; make sure none is left when the stream is handed back,
            // or the sender could wait for a credit nobody will send.
            struct credit_flush
            {
                mailbox_type& m;
                std::size_t src;
                ~credit_flush()
                {
                    m.flush_credits(src);
                }
            } flush{mailboxes_, static_cast<std::size_t>(src_)};

            // A source that is gone sends no more pages: the message it was
            // sending is lost (always reachable without dynamic membership).
            // A message that is complete and only waits for its credit to be
            // returned is kept: no credit is returned to a source that is
            // gone (flush_credits), so it finishes right away. A credit that
            // was issued before is waited for (reaping_credit): the source
            // stays reserved until then, so the pair isn't reset while the
            // credit is still in flight (see reset_gone_peers).
            if ((state_ == connection_state::initialized ||
                    state_ == connection_state::collecting ||
                    state_ == connection_state::draining_malformed) &&
                !mailboxes_.get_membership().reachable(
                    static_cast<std::size_t>(src_)))
            {
                discard_message();
                return finish(connection_state::failed);
            }

            // The source has given up on the message and sends nothing more.
            if ((state_ == connection_state::collecting ||
                    state_ == connection_state::draining_malformed) &&
                mailboxes_.closed(static_cast<std::size_t>(src_)))
            {
                discard_message();
                return finish(connection_state::failed);
            }

            switch (state_)
            {
            case connection_state::initialized:
                return receive_header();

            case connection_state::collecting:
                return collect_chunks();

            case connection_state::draining_malformed:
                return drain_malformed();

            case connection_state::reaping_credit:
                return reap_credit();

            case connection_state::decoded:
            case connection_state::failed:
                return true;

            default:
                return false;
            }
        }

    private:
        bool receive_header() noexcept
        {
            std::size_t const src_pe = static_cast<std::size_t>(src_);

            // Non-blocking: if the page is not published yet the connection
            // is re-queued unchanged and no page has been consumed.
            // The page is read in place from the rx ring and the credit is
            // returned only after its payload has been copied out.
            unsigned char const* const page = mailboxes_.peek_page(src_pe);
            if (page == nullptr)
            {
                return false;
            }

            message_header header;
            std::memcpy(&header, page, sizeof(header));

            // The page is consumed on every path below (credit returned to
            // the sender), so a failure must not lead to 'retry this page',
            // that would read the next page and silently lose the transfer.
            // Handle it as a terminal/loud failure instead.
            std::size_t chunk_size = 0;
            if (!validate_message_page(page, mailboxes_.mtu(), chunk_size,
                    mailboxes_.checksum_enabled()))
            {
                mailboxes_.release_page(src_pe);
                return handle_malformed_header(header);
            }

            // A connection always starts at a message boundary; a first chunk
            // with an index > 0 means the stream lost earlier pages
            // (unrecoverable corruption).  Fail loudly rather than collecting
            // a partial message.
            if (header.chunk_index != 0)
            {
                mailboxes_.release_page(src_pe);
                return handle_malformed_header(header);
            }

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            timer_.restart();
#endif
            expected_message_id_ = header.message_id;
            buffer_.num_chunks_ = std::make_pair(0u, 0u);

            expected_chunks_ = header.num_chunks;
            received_chunks_ = 0;
            total_size_ = header.size;
            stage_ = stream_stage::counts;
            stage_got_ = 0;

            if (!consume(page + header_size, chunk_size))
            {
                mailboxes_.release_page(src_pe);
                return handle_malformed_header(header);
            }

            mailboxes_.release_page(src_pe);
            received_chunks_++;

            if (received_chunks_ == expected_chunks_)
            {
                return finish_message();
            }

            state_ = connection_state::collecting;
            return collect_chunks();
        }

        bool collect_chunks() noexcept
        {
            std::size_t const src_pe = static_cast<std::size_t>(src_);

            // Take every page that is already published instead of going back
            // through the receiver's connection queue after each one.
            while (true)
            {
                unsigned char const* const page = mailboxes_.peek_page(src_pe);
                if (page == nullptr)
                {
                    return false;
                }

                message_header header;
                std::memcpy(&header, page, sizeof(header));

                std::size_t chunk_size = 0;
                if (!validate_message_page(page, mailboxes_.mtu(), chunk_size,
                        mailboxes_.checksum_enabled()))
                {
                    mailboxes_.release_page(src_pe);
                    return handle_malformed_page(header, false);
                }

                // Sequence cross-checks: every continuation chunk must belong
                // to the same message and arrive strictly in order.  Any
                // mismatch means the stream lost or reordered pages: fail
                // loudly.
                if (header.message_id != expected_message_id_ ||
                    header.num_chunks != expected_chunks_ ||
                    header.chunk_index != received_chunks_)
                {
                    mailboxes_.release_page(src_pe);
                    return handle_malformed_page(header, true);
                }

                if (!consume(page + header_size, chunk_size))
                {
                    mailboxes_.release_page(src_pe);
                    return handle_malformed_page(header, true);
                }
                mailboxes_.release_page(src_pe);
                received_chunks_++;

                if (received_chunks_ == expected_chunks_)
                {
                    return finish_message();
                }
            }
        }

        // A page was already consumed (credit returned to the sender) and its
        // header failed validation, or a first/continuation chunk broke
        // ordering guarantees.  The transfer cannot be salvaged: report it
        // loudly and, whenever the message extent is still parseable, drain
        // the message's remaining pages so the per-src stream realigns at the
        // next message boundary.  Never re-enters the failed state silently.
        bool handle_malformed_header(message_header const& header) noexcept
        {
            std::size_t remaining = 0;
            if (message_header_geometry_valid(header, mailboxes_.mtu()) &&
                header.chunk_index + 1 < header.num_chunks)
            {
                remaining = header.num_chunks - header.chunk_index - 1;
            }

            return drop_message(header, remaining);
        }

        // The same for a page that should have continued the message being
        // collected. Pages are neither lost nor reordered, so the number of
        // pages left is known from the message's first page, the header of this
        // one can be wrong. Only a valid page of another message (the sender
        // has given up on this one) tells what to skip itself.
        bool handle_malformed_page(
            message_header const& header, bool page_ok) noexcept
        {
            if (page_ok && header.message_id != expected_message_id_)
            {
                return handle_malformed_header(header);
            }
            return drop_message(
                header, expected_chunks_ - received_chunks_ - 1);
        }

        bool drop_message(
            message_header const& header, std::size_t const remaining) noexcept
        {
            std::fprintf(stderr,
                "%s: PE %zu: dropping malformed message from src %d "
                "(num_chunks=%u chunk_index=%u message_id=%llu "
                "size=%llu checksum=%08x, draining %zu remaining page(s))\n",
                Policy::name, mailboxes_.my_pe(), src_, header.num_chunks,
                header.chunk_index,
                static_cast<unsigned long long>(header.message_id),
                static_cast<unsigned long long>(header.size), header.checksum,
                remaining);

            if (remaining > 0)
            {
                to_drain_ = remaining;
                state_ = connection_state::draining_malformed;
                return false;    // re-queue; the pages are skipped below
            }

            return finish(connection_state::failed);
        }

        // Skip (consume + drop) the pages of the discarded message so the
        // stream realigns.  Non-blocking: if the sender has not published the
        // next page yet, re-queue and continue later.
        bool drain_malformed() noexcept
        {
            std::size_t const src_pe = static_cast<std::size_t>(src_);
            while (to_drain_ > 0)
            {
                if (mailboxes_.peek_page(src_pe) == nullptr)
                {
                    return false;
                }
                mailboxes_.release_page(src_pe);
                --to_drain_;
            }
            return finish(connection_state::failed);
        }

        // The last page was consumed: move on to the given terminal state as
        // soon as its credit has been returned.
        bool finish(connection_state const state) noexcept
        {
            post_credit_state_ = state;
            state_ = connection_state::reaping_credit;
            return reap_credit();
        }

        // Wait until the credit of the connection's last consumed page has
        // been returned before finishing.  The mailbox's credit_ready() polls
        // only (and is always true for transports that don't have to wait);
        // while it returns false the connection re-queues and the source stays
        // reserved, so no other connection can touch this source's state in
        // the mailbox.  Mirrors the final send_ready() of
        // sender_connection::poll_send(), so that a drained receiver queue
        // really means that nothing is left in flight: do_stop() derives
        // quiescence from those queues, and finishing early would let the
        // transport tear down while a credit was still on the wire.
        bool reap_credit() noexcept
        {
            // a transport that collects credits may not have sent it yet
            std::size_t const src_pe = static_cast<std::size_t>(src_);
            mailboxes_.flush_credits(src_pe);
            if (!mailboxes_.credit_ready(src_pe))
            {
                return false;
            }
            state_ = post_credit_state_;
            return true;
        }

        // ---- message stream sink ------------------------------------------
        // The message is the byte stream [counts][transmission chunks]
        // [data_][zero-copy chunk 0]...  Every page payload is pushed through
        // consume(), which routes the bytes to their final destination
        // (descriptor, the parcel data buffer, or a zero-copy chunk buffer).
        enum class stream_stage : std::uint8_t
        {
            counts,
            tchunks,
            data,
            zchunk,
            done
        };

        // Returns false on an inconsistent descriptor.
        bool consume(unsigned char const* p, std::size_t n) noexcept
        {
            while (n > 0)
            {
                switch (stage_)
                {
                case stream_stage::counts:
                {
                    std::size_t const take =
                        (std::min) (sizeof(counts_) - stage_got_, n);
                    std::memcpy(
                        reinterpret_cast<unsigned char*>(counts_) + stage_got_,
                        p, take);
                    stage_got_ += take;
                    p += take;
                    n -= take;
                    if (stage_got_ < sizeof(counts_))
                        break;
                    stage_got_ = 0;
                    std::size_t const nt = counts_[2];
                    if (counts_[0] > nt)
                        return false;
                    if (nt > max_message_chunks)
                        return false;
                    buffer_.transmission_chunks_.assign(
                        nt, buffer_type::transmission_chunk_type{});
                    stage_ = nt == 0 ? begin_data() : stream_stage::tchunks;
                    if (stage_ == stream_stage::done)
                        return false;
                    break;
                }
                case stream_stage::tchunks:
                {
                    std::size_t const total =
                        buffer_.transmission_chunks_.size() *
                        sizeof(buffer_type::transmission_chunk_type);
                    std::size_t const take = (std::min) (total - stage_got_, n);
                    std::memcpy(reinterpret_cast<unsigned char*>(
                                    buffer_.transmission_chunks_.data()) +
                            stage_got_,
                        p, take);
                    stage_got_ += take;
                    p += take;
                    n -= take;
                    if (stage_got_ < total)
                        break;
                    stage_got_ = 0;
                    stage_ = begin_data();
                    if (stage_ == stream_stage::done)
                        return false;
                    break;
                }
                case stream_stage::data:
                {
                    std::size_t const take =
                        (std::min) (buffer_.data_.size() - stage_got_, n);
                    std::memcpy(buffer_.data_.data() + stage_got_, p, take);
                    stage_got_ += take;
                    p += take;
                    n -= take;
                    if (stage_got_ < buffer_.data_.size())
                        break;
                    stage_got_ = 0;
                    if (!data_complete())
                        return false;
                    break;
                }
                case stream_stage::zchunk:
                {
                    auto& c = buffer_.chunks_[zc_idx_];
                    std::size_t const total = c.size();
                    std::size_t const take = (std::min) (total - stage_got_, n);
                    std::memcpy(
                        static_cast<unsigned char*>(c.data()) + stage_got_, p,
                        take);
                    stage_got_ += take;
                    p += take;
                    n -= take;
                    if (stage_got_ < total)
                        break;
                    stage_got_ = 0;
                    if (!next_zero_copy_chunk(zc_idx_ + 1))
                        return false;
                    break;
                }
                case stream_stage::done:
                    return false;    // trailing bytes
                }
            }
            return true;
        }

        // Called when the descriptor is complete: derive the data_ size from
        // the stream length and set up the data buffer.
        stream_stage begin_data() noexcept
        {
            std::size_t const nzc = counts_[0];
            std::uint64_t zsum = 0;
            for (std::size_t i = 0; i < nzc; ++i)
                zsum += buffer_.transmission_chunks_[i].second;
            std::uint64_t const desc = sizeof(counts_) +
                buffer_.transmission_chunks_.size() *
                    sizeof(buffer_type::transmission_chunk_type);
            if (desc + zsum > total_size_)
                return stream_stage::done;    // inconsistent
            std::size_t const dsize = total_size_ - desc - zsum;
            buffer_.size_ = dsize;
            buffer_.data_size_ = dsize;
            buffer_.data_.resize(dsize);
            buffer_.num_chunks_ = std::make_pair(counts_[0], counts_[1]);
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            // the same number the sender counts
            buffer_.data_point_.bytes_ = dsize;
#endif
            if (dsize == 0)
            {
                // (decode requires a non-empty data buffer, so this is
                // malformed for HPX; treat it as such)
                return stream_stage::done;
            }

            return stream_stage::data;
        }

        // data_ is complete.  With zero-copy chunks: allocate their buffers
        // (directly in the deserialized parcels if the zero-copy receive
        // optimization is on) and continue with the chunk bytes.
        bool data_complete() noexcept
        {
            std::size_t const nzc = counts_[0];
            if (nzc == 0)
            {
                stage_ = stream_stage::done;
                return true;
            }

            bool optimize = pp_->allow_zero_copy_receive_optimizations() &&
                !Policy::discard_received.load(std::memory_order_acquire);
            if (optimize)
            {
                buffer_.chunks_.resize(nzc);
                for (std::size_t i = 0; i != nzc; ++i)
                {
                    buffer_.chunks_[i] =
                        serialization::create_pointer_chunk(nullptr,
                            static_cast<std::size_t>(
                                buffer_.transmission_chunks_[i].second));
                }
                try
                {
                    parcels_ = hpx::parcelset::decode_parcels_zero_copy(
                        *pp_, buffer_, static_cast<std::size_t>(-1));
                    // buffer_.chunks_ now holds entries for all chunks,
                    // including the non-zero-copy (index) ones
                    optimized_ = !parcels_.empty();
                }
                catch (...)
                {
                    // Decoding schedules the actions, which throws once the
                    // runtime is shutting down.  Any other failure is
                    // reported and fails the connection.  Still consume the
                    // chunk bytes (into scratch buffers) so the stream stays
                    // in sync, and drop the message in finish_message().
                    report_drop("decoding a parcel");
                    parcels_.clear();
                }

                // Decoding reports most errors instead of throwing, it
                // returns no parcels then. The chunks don't refer to valid
                // memory in either case.
                if (!optimized_)
                {
                    dropped_ = true;
                    optimize = false;
                }
            }
            if (!optimize)
            {
                buffer_.chunks_.clear();
                buffer_.chunks_.resize(nzc);
                chunk_buffers_.resize(nzc);
                for (std::size_t i = 0; i != nzc; ++i)
                {
                    std::size_t const sz = static_cast<std::size_t>(
                        buffer_.transmission_chunks_[i].second);
                    // not make_unique, which would zero the memory
                    // NOLINTNEXTLINE(bugprone-unhandled-exception-at-new)
                    chunk_buffers_[i].reset(new char[sz == 0 ? 1 : sz]);
                    buffer_.chunks_[i] = serialization::create_pointer_chunk(
                        chunk_buffers_[i].get(), sz);
                }
            }
            zc_seen_ = 0;
            return next_zero_copy_chunk(0);
        }

        // Advance to the next zero-copy chunk at or after buffer_.chunks_[from]
        // (index-type chunks carry no bytes in the stream).
        bool next_zero_copy_chunk(std::size_t from) noexcept
        {
            while (from < buffer_.chunks_.size() &&
                buffer_.chunks_[from].type_ ==
                    serialization::chunk_type::chunk_type_index)
            {
                ++from;
            }
            if (from >= buffer_.chunks_.size())
            {
                stage_ = stream_stage::done;
                return true;
            }
            // chunks whose declared size is 0 carry no bytes
            zc_idx_ = from;
            if (buffer_.chunks_[from].size() == 0)
                return next_zero_copy_chunk(from + 1);
            ++zc_seen_;
            stage_ = stream_stage::zchunk;
            return true;
        }

        // All pages consumed: keep the message for dispatch_received.
        bool finish_message() noexcept
        {
            if (stage_ != stream_stage::done)
            {
                // truncated message: report loudly, keep the stream aligned
                std::fprintf(stderr,
                    "%s: PE %zu: message from src %d ended early\n",
                    Policy::name, mailboxes_.my_pe(), src_);
                return finish(connection_state::failed);
            }

            if (dropped_ ||
                Policy::discard_received.load(std::memory_order_acquire))
            {
                discard_message();
            }
            else
            {
                // Dispatched by the receiver once this connection is done
                // and the reservation of its source is released (see
                // dispatch_received).
                has_received_ = true;
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                buffer_.data_point_.time_ = timer_.elapsed_nanoseconds();
#endif
            }

            return finish(
                failed_ ? connection_state::failed : connection_state::decoded);
        }

    public:
        // Hand the received message to HPX. Called by the receiver after
        // this connection is done and the reservation of its source is
        // released: running an action may suspend the calling thread (if it
        // is an HPX thread), and nothing must be held then that keeps further
        // parcels from that source from being received, as the action may be
        // waiting for one of them.
        void dispatch_received() noexcept
        {
            if (!has_received_)
                return;
            has_received_ = false;

            if (Policy::discard_received.load(std::memory_order_acquire))
            {
                discard_message();
                return;
            }

            // A parcel can complete while the runtime is already shutting
            // down (e.g. a late AGAS credit decrement): scheduling its
            // action then throws.  Letting that escape this noexcept
            // function would terminate the process, so drop the message
            // instead; during shutdown nobody can use it anyway.
            try
            {
                if (optimized_)
                {
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
                    pp_->add_received_data(buffer_.data_point_);
#endif
                    hpx::parcelset::handle_received_parcels(
                        HPX_MOVE(parcels_), static_cast<std::size_t>(-1));
                }
                else
                {
                    hpx::parcelset::handle_received_parcels(
                        hpx::parcelset::decode_parcels(*pp_, HPX_MOVE(buffer_),
                            static_cast<std::size_t>(-1)),
                        static_cast<std::size_t>(-1));
                }
            }
            catch (...)
            {
                report_drop("dispatching a parcel");
            }
            discard_message();
        }

    private:
        // Lets go of what was received of the message, whether it was
        // dispatched or dropped.
        void discard_message() noexcept
        {
            parcels_.clear();
            buffer_ = buffer_type{};
            chunk_buffers_.clear();
        }

        // Whether dropped messages are reported, read once.
        static bool verbose_drops() noexcept
        {
            static bool const verbose =
                std::getenv(Policy::verbose_variable) != nullptr;
            return verbose;
        }

        // A message is dropped silently only while the runtime is shutting
        // down (a late parcel, e.g. an AGAS credit decrement, can no longer
        // be dispatched then).  A failure at any other time is logged and
        // marks the connection as failed, but the job keeps running: the
        // stream stays aligned because every page of the message is consumed.
        // Must be called from inside a catch handler.
        void report_drop(char const* what) noexcept
        {
            if (Policy::discard_received.load(std::memory_order_acquire) ||
                hpx::is_stopped_or_shutting_down())
            {
                if (verbose_drops())
                {
                    std::fprintf(stderr,
                        "%s: PE %zu: dropped a message from src %d while %s "
                        "(runtime shutting down)\n",
                        Policy::name, mailboxes_.my_pe(), src_, what);
                }
                return;
            }

            // building the message may allocate; this function is noexcept
            try
            {
                std::string reason;
                try
                {
                    throw;
                }
                catch (std::exception const& e)
                {
                    reason = e.what();
                }
                catch (...)
                {
                    reason = "unknown exception";
                }
                LPT_(error)
                    << Policy::name << ": PE " << mailboxes_.my_pe()
                    << ": failed while " << what << ": " << reason
                    << " (src=" << src_ << " size=" << total_size_
                    << " nzc=" << counts_[0] << " nnzc=" << counts_[1] << ")";
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (...)
            {
            }
            failed_ = true;
        }

        connection_state state_;
        int src_;
        mailbox_type& mailboxes_;
        Parcelport* pp_;

        buffer_type buffer_;
        std::uint32_t counts_[3] = {0, 0, 0};
        stream_stage stage_ = stream_stage::counts;
        std::size_t stage_got_ = 0;
        std::size_t total_size_ = 0;
        std::size_t zc_idx_ = 0;
        std::size_t zc_seen_ = 0;
        bool optimized_ = false;
        bool dropped_ = false;
        bool failed_ = false;
        bool has_received_ = false;    // a message waits for dispatch_received
        std::vector<parcelset::parcel> parcels_;
        std::vector<std::unique_ptr<char[]>> chunk_buffers_;
        std::uint32_t expected_chunks_;
        std::uint32_t received_chunks_;

        // message_id of the message currently being collected (validated
        // against every continuation chunk).
        std::uint64_t expected_message_id_ = 0;

        // Terminal state reached after the 'reaping_credit' wait completes:
        // 'decoded' for a successful transfer, 'failed' after a malformed
        // drain.  Set by the transition that enters 'reaping_credit'.
        connection_state post_credit_state_ = connection_state::decoded;

        // Pages left to skip while draining a discarded message.
        std::size_t to_drain_ = 0;

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        // started with the first page of the message
        hpx::chrono::high_resolution_timer timer_;
#endif
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
