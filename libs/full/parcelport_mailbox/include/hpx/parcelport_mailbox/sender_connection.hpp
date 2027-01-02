//  Copyright (c) 2026 Christopher Taylor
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
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/serialization.hpp>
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
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::mailbox {

    template <typename Policy>
    struct sender;

    // Sends one message. Policy describes the parcelport, see docs/index.rst
    // of this module.
    template <typename Policy>
    struct sender_connection
      : parcelset::parcelport_connection<sender_connection<Policy>>
    {
    private:
        using sender_type = sender<Policy>;
        using mailbox_type = typename Policy::mailbox_type;
        using locality_type = typename Policy::locality_type;

    public:
        // there is the destination as the parcels name it: the parcelport's
        // connection cache files the connection under it, so it is kept as
        // it is (of a transport whose peers come and go, it names a run, not
        // only a rank, see parcelport_base::run_locality).
        sender_connection(
            sender_type* s, parcelset::locality there, mailbox_type* mailboxes)
          : sender_(s)
          , dst_(there.get<locality_type>().rank())
          , mailboxes_(mailboxes)
          , there_(HPX_MOVE(there))
        {
        }

        constexpr parcelset::locality const& destination() const noexcept
        {
            return there_;
        }

        constexpr int dst() const noexcept
        {
            return dst_;
        }

        static constexpr void verify_(
            parcelset::locality const& /* parcel_locality_id */) noexcept
        {
        }

        using handler_type = hpx::move_only_function<void(error_code const&)>;
        using post_handler_type = hpx::move_only_function<void(
            error_code const&, parcelset::locality const&,
            std::shared_ptr<sender_connection>)>;

        // Store the completion handlers and prepare the parcel for sending.
        // The actual sending is driven by poll_send() from one progress
        // thread at a time under the sender's per-destination reservation
        // (each destination is single-flight).
        void async_write(handler_type&& handler,
            post_handler_type&& parcel_postprocess) noexcept
        {
            HPX_ASSERT(!handler_);
            HPX_ASSERT(!this->buffer_.data_.empty());

            handler_ = HPX_MOVE(handler);
            postprocess_handler_ = HPX_MOVE(parcel_postprocess);

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            timer_.restart();
#endif
            prepare();

            // The queued (non send-immediate) path hands the
            // connection over here, so it has to be queued for progress.
            if (postprocess_handler_)
                enqueue();
        }

        // Non-blocking send driver.  Sends as many chunks as the transport
        // admits in this call (each via the non-blocking page_batch of the
        // mailbox, gated by send_ready() for transports that allow only one
        // batch in flight per destination) and returns true when the connection
        // is complete (the sender calls finish() then), false when one or more
        // chunks remain but either no credit is left or the previous batch is
        // still in flight, in which case the connection must be re-queued.
        // The sender holds this connection's destination reservation for the
        // whole transfer, so poll_send() never interleaves with another
        // concurrent connection to the same destination.
        bool poll_send() noexcept;

        // The first part of poll_send(): returns true when all chunks are sent,
        // false if some remain. Doesn't call any handlers.
        bool send_chunks() noexcept;

    private:
        void enqueue();
        void prepare() noexcept;
        std::size_t chunk_pieces(std::uint32_t chunk_idx) noexcept;
        message_header chunk_header(
            std::uint32_t chunk_idx, std::uint32_t checksum) const noexcept;
        std::size_t stage_chunk(
            std::uint32_t chunk_idx, unsigned char* buffer) noexcept;

        // Calls the handlers. The reservation of the destination was given up
        // before (see sender::background_work), so this must not use the
        // mailboxes.
        void finish() noexcept;

        // Whether the destination has got a part of the message, and waits for
        // the rest.
        constexpr bool partly_sent() const noexcept
        {
            return chunk_idx_ != 0 && chunk_idx_ < num_chunks_;
        }

        // The rest of the message isn't sent: finish() hands ec to the
        // handlers.
        void fail(error_code const& ec)
        {
            error_ = ec;

            // The receiver can decode the archive before the zero-copy chunks
            // have arrived. Once all of the archive was sent it may own the
            // credits of the ids in there, they mustn't be returned here then
            // (see parcel_buffer::note_written).
            auto const& transferred =
                this->buffer_.message_credits_transferred_;
            if (transferred != nullptr && chunk_idx_ != 0 &&
                static_cast<std::size_t>(chunk_idx_) * available_payload_ >=
                    desc_.size() + this->buffer_.data_.size())
            {
                transferred->store(true, std::memory_order_release);
            }
        }

        friend struct sender<Policy>;

        sender_type* sender_;
        int dst_;
        mailbox_type* mailboxes_;

        parcelset::locality there_;

        handler_type handler_;
        post_handler_type postprocess_handler_;

        // The message is one byte stream: [descriptor][data_][zero-copy
        // chunk 0][zero-copy chunk 1]...  The descriptor carries the chunk
        // counts and the transmission chunk table so the receiver can set up
        // the chunk buffers; the chunk bytes are staged straight from their
        // owners into the pages (no serialization-time copy).
        struct segment
        {
            unsigned char const* ptr;
            std::size_t len;
            std::size_t start;    // offset of this segment in the stream
        };
        std::vector<unsigned char> desc_;
        std::vector<segment> segs_;
        std::size_t seg_hint_ = 0;

        // The pieces of the payload of the page being sent: the parts of
        // the segments that make it up (see chunk_pieces). Room for all of
        // them is reserved before a message is sent.
        std::vector<page_piece> pieces_;

        std::uint32_t num_chunks_ = 0;
        std::uint32_t chunk_idx_ = 0;
        std::size_t total_data_size_ = 0;
        std::size_t available_payload_ = 0;
        std::uint64_t message_id_ = 0;
        error_code error_;    // the message can't be sent

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        hpx::chrono::high_resolution_timer timer_;
#endif

        // True while this connection holds the single-flight reservation on
        // its destination (see sender::busy_dsts_).  Only manipulated by the
        // sender under connections_mtx_.
        bool reserved_dst_ = false;
    };

    template <typename Policy>
    void sender_connection<Policy>::prepare() noexcept
    {
        auto& mailboxes = *mailboxes_;

        // Descriptor: chunk counts + transmission chunk table (the same
        // information the MPI parcelport sends in its header).
        using tchunk_type = parcel_buffer<>::transmission_chunk_type;
        auto const& tch = this->buffer_.transmission_chunks_;
        std::uint32_t const counts[3] = {this->buffer_.num_chunks_.first,
            this->buffer_.num_chunks_.second,
            static_cast<std::uint32_t>(tch.size())};
        desc_.resize(sizeof(counts) + tch.size() * sizeof(tchunk_type));
        std::memcpy(desc_.data(), counts, sizeof(counts));
        if (!tch.empty())
        {
            std::memcpy(desc_.data() + sizeof(counts),
                static_cast<void const*>(tch.data()),
                tch.size() * sizeof(tchunk_type));
        }

        segs_.clear();
        std::size_t pos = 0;
        auto add = [&](void const* p, std::size_t n) {
            if (n == 0)
                return;
            segs_.push_back({static_cast<unsigned char const*>(p), n, pos});
            pos += n;
        };
        add(desc_.data(), desc_.size());
        add(this->buffer_.data_.data(), this->buffer_.data_.size());
        for (auto const& c : this->buffer_.chunks_)
        {
            if (c.type_ == serialization::chunk_type::chunk_type_pointer ||
                c.type_ == serialization::chunk_type::chunk_type_const_pointer)
            {
                add(c.data(), c.size());
            }
        }
        seg_hint_ = 0;

        // a page holds parts of all segments at most, and the header
        pieces_.clear();
        pieces_.reserve(segs_.size());

        this->buffer_.size_ = this->buffer_.data_.size();
        this->buffer_.data_size_ = this->buffer_.data_.size();
        total_data_size_ = pos;
        available_payload_ = mailboxes.mtu() - header_size;

        chunk_idx_ = 0;

        std::size_t const num_chunks =
            (total_data_size_ + available_payload_ - 1) / available_payload_;
        if (num_chunks > max_message_chunks)
        {
            // The receiver would reject the pages: send none, finish() hands
            // the error to the handlers. Not all callers look at it, so print
            // it as well.
            std::fprintf(stderr,
                "%s: PE %zu: dropping a message to dst %d, its %zu bytes "
                "need more than %zu pages; raise hpx.parcel.%s.mtu (%zu)\n",
                Policy::name, mailboxes.my_pe(), dst_, total_data_size_,
                max_message_chunks, Policy::name, mailboxes.mtu());
            num_chunks_ = 0;
            error_ = error_code(
                hpx::error::network_error, hpx::throwmode::lightweight);
            return;
        }

        error_ = error_code();
        num_chunks_ = (std::max) (static_cast<std::uint32_t>(num_chunks),
            std::uint32_t(1));

        message_id_ = mailboxes.next_message_id();
    }

    // The pieces of the payload of one page: the parts of the segments that
    // hold the stream bytes [offset, offset + chunk_size). Returns the number
    // of payload bytes (0 for an empty chunk).
    template <typename Policy>
    std::size_t sender_connection<Policy>::chunk_pieces(
        std::uint32_t chunk_idx) noexcept
    {
        std::size_t const offset =
            static_cast<std::size_t>(chunk_idx) * available_payload_;
        std::size_t const chunk_size = chunk_size_for(
            chunk_idx, num_chunks_, total_data_size_, available_payload_);

        // the capacity was reserved in prepare(): no allocation here
        pieces_.clear();
        std::size_t done = 0;
        if (chunk_size > 0)
        {
            std::size_t si = seg_hint_;
            while (si > 0 && segs_[si].start > offset)
                --si;
            while (si + 1 < segs_.size() &&
                segs_[si].start + segs_[si].len <= offset)
                ++si;
            seg_hint_ = si;
            while (done < chunk_size)
            {
                auto const& sg = segs_[si];
                std::size_t const so = offset + done - sg.start;
                std::size_t const n =
                    (std::min) (sg.len - so, chunk_size - done);
                HPX_ASSERT(pieces_.size() < pieces_.capacity());
                pieces_.push_back({sg.ptr + so, n});
                done += n;
                if (done < chunk_size)
                    ++si;
            }
        }
        return chunk_size;
    }

    // Protect the payload when checksumming is enabled; the receiver
    // recomputes the checksum over the exact same transferred region. Header
    // integrity is guaranteed by the receiver's structural/geometry
    // validation instead. Both sides must agree on the setting (it must be
    // identical on every PE via hpx.parcel.<name>.checksum).
    template <typename Policy>
    message_header sender_connection<Policy>::chunk_header(
        std::uint32_t chunk_idx, std::uint32_t checksum) const noexcept
    {
        return message_header{total_data_size_, total_data_size_, num_chunks_,
            chunk_idx,
            static_cast<std::uint32_t>(total_data_size_ & 0xFFFFFFFF),
            static_cast<std::uint32_t>(total_data_size_ >> 32), message_id_,
            checksum};
    }

    // Stage one page: gather its pieces (see chunk_pieces) into the buffer,
    // then header + payload checksum. The actual transfer is done by the
    // caller. Returns the number of payload bytes staged (0 for an empty
    // chunk).
    template <typename Policy>
    std::size_t sender_connection<Policy>::stage_chunk(
        std::uint32_t chunk_idx, unsigned char* buffer) noexcept
    {
        std::size_t const chunk_size = chunk_pieces(chunk_idx);

        unsigned char* const out = buffer + sizeof(message_header);
        std::size_t done = 0;
        for (std::size_t i = 0; i != pieces_.size(); ++i)
        {
            std::memcpy(out + done, pieces_[i].data, pieces_[i].size);
            done += pieces_[i].size;
        }

        message_header const header = chunk_header(chunk_idx,
            mailboxes_->checksum_enabled() ? page_checksum(out, chunk_size) :
                                             0);
        std::memcpy(buffer, &header, sizeof(header));

        return chunk_size;
    }

    // Non-blocking send driver: stage and transfer as many chunks as the
    // transport admits in this call (send_credits() polls the credit once).
    // Returns true when the entire multi-chunk transfer is complete and the
    // transport doesn't need the pages anymore, false while chunks remain but
    // either no credit is left or a batch to this destination is still in
    // flight, in which case the caller must re-queue the connection.  Never
    // blocks.  The sender holds this connection's destination reservation for
    // the whole transfer, so this never interleaves with another concurrent
    // connection to the same destination.
    template <typename Policy>
    bool sender_connection<Policy>::send_chunks() noexcept
    {
        auto& mailboxes = *mailboxes_;
        std::size_t const dst = static_cast<std::size_t>(dst_);

        while (chunk_idx_ < num_chunks_)
        {
            // A destination that is gone returns no credit anymore: the
            // message fails, finish() hands the error to the handlers (as
            // for a broken connection of another parcelport, which reports
            // that its peer went away as locality_was_disconnected as well).
            // Pages that were sent are found by nobody. The same for a
            // connection of a run that has ended while a new run of the rank
            // is reachable: a rank may be reset and a new run join on it
            // while a connection of the old run waits (e.g. one promoted
            // while the reset held the destination, see sender::hand_over),
            // its pages must not reach the new run. Checked before each
            // batch, as the rank may be reset between two of them.
            if (!reaches_run(
                    mailboxes.get_membership(), there_.get<locality_type>()))
            {
                fail(error_code(hpx::error::locality_was_disconnected,
                    hpx::throwmode::lightweight));
                return true;
            }

            // Send as many pages as there is credit for in one batch: stage
            // them into consecutive tx slots and publish them together.
            // send_credits() is 0 if the window is full or the previous batch
            // to this destination is still in flight; staging (memcpy +
            // checksum) only happens when a batch can actually go out, so a
            // poll that finds no credit costs nothing.
            std::size_t const credits = mailboxes.send_credits(dst);
            if (credits == 0)
            {
                return false;    // requeue and retry later
            }

            std::size_t const n = (std::min) (credits,
                static_cast<std::size_t>(num_chunks_ - chunk_idx_));

            typename mailbox_type::page_batch batch(mailboxes, dst);
            for (std::size_t k = 0; k < n; ++k)
            {
                std::uint32_t const idx =
                    chunk_idx_ + static_cast<std::uint32_t>(k);
                if constexpr (mailbox_type::direct_tx)
                {
                    // The page is written from its pieces, with the
                    // checksum computed on the way (see put_page_words): no
                    // staging copy. The pieces have been read when this
                    // returns.
                    chunk_pieces(idx);
                    batch.put_pieces(k, chunk_header(idx, 0), pieces_.data(),
                        pieces_.size());
                }
                else
                {
                    std::size_t const chunk_size =
                        stage_chunk(idx, mailboxes.tx_page_at(dst, k));
                    batch.put_page(k, header_size + chunk_size);
                }
            }
            batch.publish(n);

            chunk_idx_ += static_cast<std::uint32_t>(n);
        }
        return true;
    }

    template <typename Policy>
    bool sender_connection<Policy>::poll_send() noexcept
    {
        if (!send_chunks())
        {
            return false;
        }

        // The final batch may still be in flight here: do_stop() derives
        // quiescence from the sender/receiver connection queues, so finishing
        // now, with has_pending() already false, would let shutdown tear the
        // transport down while the very last parcel was still on the wire.
        // Wait for it before releasing the destination reservation:
        // send_ready() polls only, so the caller re-queues this connection
        // (reservation held) until the batch has completed locally (the
        // source pages are reusable; that the pages arrive is guaranteed by
        // the barrier in do_stop()).  Always true for transports that don't
        // have to wait, and for what a locality sends to itself.  Also after
        // an error (e.g. the destination is gone): an earlier batch of the
        // message may still be in flight, and the pair mustn't be reset
        // before it has completed (see reset_gone_peers), which releasing
        // the reservation would allow.  An error before any batch went out
        // finds nothing in flight.
        if (!mailboxes_->send_ready(static_cast<std::size_t>(dst_)))
        {
            return false;    // final batch in flight: requeue and retry later
        }

        return true;
    }

    template <typename Policy>
    void sender_connection<Policy>::enqueue()
    {
        sender_->add(this->shared_from_this());
    }

    template <typename Policy>
    void sender_connection<Policy>::finish() noexcept
    {
        // The handlers may reuse this connection right away (async_write),
        // so they are moved out before they are called.
        error_code const ec = error_;

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        // before the handlers run: the counters include the message once the
        // caller knows that it was sent
        if (!ec)
        {
            this->buffer_.data_point_.time_ = timer_.elapsed_nanoseconds();
            sender_->add_sent_data(this->buffer_.data_point_);
        }
#endif

        handler_type handler;
        std::swap(handler, handler_);
        handler(ec);

        // The second handler returns this connection to the cache, the next
        // message is encoded into the same buffer (with sendimm=0).
        this->buffer_.clear();

        hpx::move_only_function<void(error_code const&,
            parcelset::locality const&, std::shared_ptr<sender_connection>)>
            postprocess_handler;
        std::swap(postprocess_handler, postprocess_handler_);
        if (postprocess_handler)
        {
            postprocess_handler(ec, there_, this->shared_from_this());
        }
    }
}    // namespace hpx::parcelset::policies::mailbox

#endif
