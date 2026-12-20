//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2014 Thomas Heller
//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2011 Katelyn Kufahl
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP)
#include <hpx/assert.hpp>
#include <hpx/modules/asio.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/parcelport_tcp/locality.hpp>

#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__)
#include <winsock2.h>
#endif
#include <asio/bind_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/dispatch.hpp>
#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>
#include <asio/read.hpp>
#include <asio/strand.hpp>
#include <asio/write.hpp>

// The asio support includes termios.h.
// The termios.h file on ppc64le defines these macros, which
// are also used by blaze, blaze_tensor as Template names.
// Make sure we undefine them before continuing.
#undef VT1
#undef VT2

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <system_error>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::tcp {

    class sender : public parcelset::parcelport_connection<sender>
    {
        using postprocess_handler_type =
            hpx::move_only_function<void(std::error_code const&)>;

    public:
        // Construct a sending parcelport_connection with the given io_context.
        sender(::asio::io_context& io_service,
            parcelset::locality const& locality_id,
            [[maybe_unused]] parcelset::parcelport* pp)
          : strand_(io_service.get_executor())
          , socket_(io_service)
          , ack_(false)
          , there_(locality_id)
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
          , pp_(pp)
#endif
        {
        }

        ~sender()
        {
            // gracefully and portably shutdown the socket
            if (socket_.is_open())
            {
                // NOLINTBEGIN(bugprone-unused-return-value)
                std::error_code ec;
                socket_.shutdown(::asio::ip::tcp::socket::shutdown_both, ec);

                // close the socket to give it back to the OS
                socket_.close(ec);
                // NOLINTEND(bugprone-unused-return-value)
            }
        }

        // Get the socket associated with the parcelport_connection.
        ::asio::ip::tcp::socket& socket() noexcept
        {
            return socket_;
        }

        parcelset::locality const& destination() const noexcept
        {
            return there_;
        }

        // Close the socket and mark the in-flight operation as aborted with
        // abort_ec so pending async_write or async_read completes promptly.
        void shutdown(std::error_code const& abort_ec)
        {
            ::asio::dispatch(strand_, [self = shared_from_this(), abort_ec]() {
                if (!self->aborted_)
                {
                    self->aborted_ = true;
                    self->abort_error_ = abort_ec;
                }

                if (self->socket_.is_open())
                {
                    // NOLINTBEGIN(bugprone-unused-return-value)
                    std::error_code ec;
                    self->socket_.shutdown(
                        ::asio::ip::tcp::socket::shutdown_both, ec);
                    self->socket_.close(ec);
                    // NOLINTEND(bugprone-unused-return-value)
                }
            });
        }

        void verify_(
            [[maybe_unused]] parcelset::locality const& parcel_locality_id)
            const
        {
#if defined(HPX_DEBUG)
            std::error_code ec;
            ::asio::ip::tcp::socket::endpoint_type const endpoint =
                socket_.remote_endpoint(ec);

            locality const& impl = parcel_locality_id.get<locality>();

            // We just ignore failures here. Those are the reason for
            // remote endpoint not connected errors which occur
            // when the runtime is in hpx::state::shutdown. The address
            // connected to is one of the addresses of the destination.
            if (!ec)
            {
                HPX_ASSERT(impl.has_address(endpoint.address().to_string()));
                HPX_ASSERT(impl.port() == endpoint.port());
            }
#endif
        }

        template <typename Handler, typename ParcelPostprocess>
        void async_write(
            Handler&& handler, ParcelPostprocess&& parcel_postprocess)
        {
#if defined(HPX_TRACK_STATE_OF_OUTGOING_TCP_CONNECTION)
            HPX_ASSERT(state_ == state_send_pending);
#endif
            HPX_ASSERT(!buffer_.data_.empty());
            HPX_ASSERT(!handler_);
            HPX_ASSERT(!postprocess_handler_);

            handler_ = HPX_FORWARD(Handler, handler);
            postprocess_handler_ =
                HPX_FORWARD(ParcelPostprocess, parcel_postprocess);
            HPX_ASSERT(handler_);
            HPX_ASSERT(postprocess_handler_);

#if defined(HPX_TRACK_STATE_OF_OUTGOING_TCP_CONNECTION)
            state_ = state_async_write;
#endif
            /// Increment sends and begin timer.
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            buffer_.data_point_.time_ = timer_.elapsed_nanoseconds();
#endif
            // Write the serialized data to the socket. We use "gather-write"
            // to send both the header and the data in a single write operation.
            std::vector<::asio::const_buffer> buffers;
            buffers.emplace_back(&buffer_.size_, sizeof(buffer_.size_));
            buffers.emplace_back(
                &buffer_.data_size_, sizeof(buffer_.data_size_));

            // add chunk description
            buffers.emplace_back(
                &buffer_.num_chunks_, sizeof(buffer_.num_chunks_));

            std::vector<parcel_buffer_type::transmission_chunk_type>& chunks =
                buffer_.transmission_chunks_;
            if (!chunks.empty())
            {
                buffers.emplace_back(chunks.data(),
                    chunks.size() *
                        sizeof(parcel_buffer_type::transmission_chunk_type));

                // add main buffer holding data which was serialized normally
                buffers.emplace_back(::asio::buffer(buffer_.data_));

                // now add chunks themselves, those hold zero-copy serialized chunks
                for (serialization::serialization_chunk& c : buffer_.chunks_)
                {
                    if (c.type_ ==
                            serialization::chunk_type::chunk_type_pointer ||
                        c.type_ ==
                            serialization::chunk_type::chunk_type_const_pointer)
                    {
                        buffers.emplace_back(std::as_const(c).data(), c.size_);
                    }
                }
            }
            else
            {
                // add main buffer holding data which was serialized normally
                buffers.emplace_back(::asio::buffer(buffer_.data_));
            }

            // Serialize initiation, all composed-operation continuations, and
            // teardown shutdown() on strand_ so socket closure never races
            // with active async_write / async_read operations.
            ::asio::post(strand_,
                [self = shared_from_this(),
                    buffers = HPX_MOVE(buffers)]() mutable {
                    if (self->aborted_ || !self->socket_.is_open())
                    {
                        std::error_code const ec = self->aborted_ ?
                            self->abort_error_ :
                            ::asio::error::make_error_code(
                                ::asio::error::not_connected);
                        self->handle_write(ec, std::size_t(0));
                        return;
                    }

                    ::asio::async_write(self->socket_, buffers,
                        ::asio::bind_executor(self->strand_,
                            [self](
                                std::error_code const& ec, std::size_t bytes) {
                                self->handle_write(ec, bytes);
                            }));
                });
        }

    private:
        static void reset_handler(postprocess_handler_type handler)
        {
            handler.reset();
        }

        // The errors a write (or the read of the acknowledgment) fails with
        // if the peer went away: it reset or aborted the connection, closed
        // it, or the connection broke.
        static bool is_lost_peer(std::error_code const& e)
        {
            using ::asio::error::make_error_code;
            return e == make_error_code(::asio::error::connection_aborted) ||
                e == make_error_code(::asio::error::connection_reset) ||
                e == make_error_code(::asio::error::broken_pipe) ||
                e == make_error_code(::asio::error::not_connected) ||
                e == make_error_code(::asio::error::eof);
        }

        // The errors of a lost peer (see is_lost_peer) are reported to the
        // parcel layer as hpx::error::locality_was_disconnected, the error all
        // of HPX uses for a lost locality (see
        // hpx::parcelset::is_locality_lost_error()), so that the code above
        // the parcelport doesn't have to know the errors of TCP. Any other
        // error is passed on as it is.
        static std::error_code report_lost_peer(std::error_code const& e)
        {
            if (is_lost_peer(e))
            {
                return make_system_error_code(
                    hpx::error::locality_was_disconnected,
                    throwmode::lightweight);
            }
            return e;
        }

        static void report_callback_error(std::exception_ptr ep) noexcept
        {
            if (!ep)
            {
                return;
            }
            try
            {
                hpx::report_error(HPX_MOVE(ep));
            }
            catch (...)
            {
                // Keep cleanup and ACK waits protected even if a custom error
                // hook throws.
            }
        }

        // Call the write handlers of the parcels of the message with the
        // given error.
        std::exception_ptr call_write_handlers(std::error_code const& e)
        {
            std::exception_ptr callback_ep;
            try
            {
                // just call initial handler
                handler_(e);
            }
            catch (...)
            {
                callback_ep = std::current_exception();
            }

            postprocess_handler_type handler;
            std::swap(handler, handler_);

            if (threads::threadmanager_is(hpx::state::running))
            {
                // the handler needs to be reset on an HPX thread (it destroys
                // the parcel, which in turn might invoke HPX functions)
                threads::thread_init_data data(
                    threads::make_thread_function_nullary(
                        &sender::reset_handler, HPX_MOVE(handler)),
                    "sender::reset_handler");

                try
                {
                    threads::register_thread(data);
                }
                catch (hpx::exception const&)
                {
                    // only a shutdown that started after the check above is
                    // expected here, anything else is a real error
                    if (threads::threadmanager_is(hpx::state::running))
                        throw;

                    // data still owns the handler and destroys it here instead
                    // of letting the exception terminate the io thread
                }
            }
            else
            {
                reset_handler(HPX_MOVE(handler));
            }
            return callback_ep;
        }

        /// handle completed write operation
        void handle_write(
            std::error_code const& write_error, std::size_t /* bytes */)
        {
#if defined(HPX_TRACK_STATE_OF_OUTGOING_TCP_CONNECTION)
            state_ = state_handle_write;
#endif
            std::error_code effective_ec = report_lost_peer(write_error);
            if (aborted_ && abort_error_)
            {
                effective_ec = abort_error_;
            }

            std::exception_ptr callback_ep;
#if defined(HPX_HAVE_FORCE_DISCONNECT)
            // A successful write means only that the kernel has accepted the
            // data: if the peer was killed, the kernel finds out only later,
            // and the message is lost. Call the write handlers once the
            // acknowledgment is read (see handle_read_ack), so that they can
            // report the loss.
            if (effective_ec)
            {
                callback_ep = call_write_handlers(effective_ec);
            }
#else
            callback_ep = call_write_handlers(effective_ec);
#endif

            if (effective_ec)
            {
                // inform post-processing handler of error as well
                hpx::move_only_function<void(std::error_code const&,
                    parcelset::locality const&, std::shared_ptr<sender>)>
                    postprocess_handler;
                std::swap(postprocess_handler, postprocess_handler_);
                postprocess_handler(effective_ec, there_, shared_from_this());
                report_callback_error(HPX_MOVE(callback_ep));
                return;
            }

            // Report any callback exception without waiting for the peer's
            // ACK, while keeping the ACK wait protected from a throwing hook.
            report_callback_error(HPX_MOVE(callback_ep));

            // complete data point and push back onto gatherer
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
            buffer_.data_point_.time_ =
                timer_.elapsed_nanoseconds() - buffer_.data_point_.time_;
            pp_->add_sent_data(buffer_.data_point_);
#endif

            // now handle the acknowledgment byte which is sent by the receiver
            if (aborted_ || !socket_.is_open())
            {
                std::error_code const ec = aborted_ ?
                    abort_error_ :
                    ::asio::error::make_error_code(
                        ::asio::error::not_connected);
                handle_read_ack(ec);
                return;
            }

#if defined(__linux) || defined(linux) || defined(__linux__)
            ::asio::detail::socket_option::boolean<IPPROTO_TCP, TCP_QUICKACK>
                quickack(true);
            std::error_code option_ec;
            // NOLINTNEXTLINE(bugprone-unused-return-value)
            socket_.set_option(quickack, option_ec);
#endif

            ::asio::async_read(socket_, ::asio::buffer(&ack_, sizeof(ack_)),
                ::asio::bind_executor(strand_,
                    [self = shared_from_this()](std::error_code const& ec,
                        std::size_t) { self->handle_read_ack(ec); }));
        }

        void handle_read_ack(std::error_code const& read_error)
        {
            std::error_code const e = report_lost_peer(read_error);
            bool const was_aborted = aborted_ && abort_error_;
            std::error_code const effective_ec = was_aborted ? abort_error_ : e;

#if defined(HPX_TRACK_STATE_OF_OUTGOING_TCP_CONNECTION)
            state_ = state_handle_read_ack;
#endif

            std::exception_ptr callback_ep;
#if defined(HPX_HAVE_FORCE_DISCONNECT)
            // The message was written (see handle_write). If the
            // acknowledgment can't be read because the peer is gone or
            // teardown aborted the connection, report that error to the write
            // handlers so callers don't wait for a reply forever.
            std::error_code const handler_ec = was_aborted ?
                abort_error_ :
                (is_lost_peer(read_error) ? e : std::error_code());
            callback_ep = call_write_handlers(handler_ec);
#endif
            buffer_.clear();

            // Call post-processing handler, which will send remaining pending
            // parcels. Pass along the connection so it can be reused if more
            // parcels have to be sent.
            hpx::move_only_function<void(std::error_code const&,
                parcelset::locality const&, std::shared_ptr<sender>)>
                postprocess_handler;
            std::swap(postprocess_handler, postprocess_handler_);
            postprocess_handler(effective_ec, there_, shared_from_this());
            report_callback_error(HPX_MOVE(callback_ep));
        }

        // Strand serializing socket operations, continuations, and shutdown().
        ::asio::strand<::asio::io_context::executor_type> strand_;

        // Socket for the parcelport_connection.
        ::asio::ip::tcp::socket socket_;

        bool ack_;

        // the other (receiving) end of this connection
        parcelset::locality there_;

        // Counters and their data containers.
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        hpx::chrono::high_resolution_timer timer_;
        parcelset::parcelport* pp_;
#endif

        std::error_code abort_error_;
        bool aborted_ = false;

        postprocess_handler_type handler_;
        hpx::move_only_function<void(std::error_code const&,
            parcelset::locality const&, std::shared_ptr<sender>)>
            postprocess_handler_;
    };
}    // namespace hpx::parcelset::policies::tcp

#endif
