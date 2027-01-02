//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/errors.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parcelport_tcp/connection_handler.hpp>
#include <hpx/parcelport_tcp/sender.hpp>

#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>

#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {
    class test_connection_handler
      : public hpx::parcelset::policies::tcp::connection_handler
    {
    public:
        using connection_handler::connection_handler;

        void queue_pending(
            hpx::parcelset::locality const& dest, write_handler_type handler)
        {
            // Seed the pending queue without starting another connection.
            hpx::parcelset::parcel p;
            enqueue_parcels(dest, &p, &handler, 1);
        }

        void mark_write_started()
        {
            ++operations_in_flight_;
        }

        void mark_write_finished()
        {
            --operations_in_flight_;
        }
    };
}    // namespace

void test_flush(char const* argv0, bool async)
{
    hpx::util::set_hpx_prefix("/");
    std::vector<std::string> const config{"[hpx.parcel]", "address = 127.0.0.1",
        "port = 0", "[hpx.parcel.tcp]", "flush_timeout = 100"};
    hpx::util::runtime_configuration const ini(
        argv0, hpx::runtime_mode::console, config);
    hpx::threads::policies::callback_notifier const notifier;
    test_connection_handler parcelport(ini, notifier);
    HPX_TEST(parcelport.run(false));

    ::asio::io_context io;
    ::asio::ip::tcp::acceptor listener(
        io, {::asio::ip::address_v4::loopback(), 0});
    auto const destination =
        hpx::parcelset::locality(hpx::parcelset::policies::tcp::locality(
            "127.0.0.1", listener.local_endpoint().port()));

    hpx::error_code ec;
    using connection_type =
        decltype(parcelport.create_connection(destination, ec));
    connection_type connection;
    if (async)
    {
        std::promise<connection_type> ready;
        auto future = ready.get_future();
        parcelport.async_create_connection(
            destination, [&ready](auto sender, std::error_code) {
                ready.set_value(std::move(sender));
            });
        connection = future.get();
    }
    else
        connection = parcelport.create_connection(destination, ec);
    HPX_TEST(connection != nullptr);
    if (!connection)
    {
        parcelport.stop();
        return;
    }

    ::asio::ip::tcp::socket frozen_peer(io);
    listener.accept(frozen_peer);
    connection->buffer_.data_ = {'x'};
    connection->buffer_.size_ = 1;
    connection->buffer_.data_size_ = 1;

    auto write_done = std::make_shared<std::promise<std::error_code>>();
    auto ack_done = std::make_shared<std::promise<std::error_code>>();
    std::future<std::error_code> write_result = write_done->get_future();
    std::future<std::error_code> ack_result = ack_done->get_future();
    parcelport.mark_write_started();
    connection->async_write(
        [write_done](std::error_code const& write_ec) {
            write_done->set_value(write_ec);
        },
        [&parcelport, ack_done](
            std::error_code const& ack_ec, auto const&, auto) {
            parcelport.mark_write_finished();
            ack_done->set_value(ack_ec);
        });

#if defined(HPX_HAVE_FORCE_DISCONNECT)
    HPX_TEST(write_result.wait_for(std::chrono::milliseconds(0)) ==
        std::future_status::timeout);
#else
    HPX_TEST(write_result.wait_for(std::chrono::seconds(5)) ==
        std::future_status::ready);
#endif
    HPX_TEST(ack_result.wait_for(std::chrono::milliseconds(0)) ==
        std::future_status::timeout);

    std::promise<std::error_code> queued_done;
    auto queued_result = queued_done.get_future();
    // The port is bound but never listens. Shutdown must cancel this
    // connection attempt as well as the established peer's missing ACK.
    ::asio::ip::tcp::acceptor unopened(io);
    unopened.open(::asio::ip::tcp::v4());
    unopened.bind({::asio::ip::address_v4::loopback(), 0});
    auto const connecting =
        hpx::parcelset::locality(hpx::parcelset::policies::tcp::locality(
            "127.0.0.1", unopened.local_endpoint().port()));
    parcelport.queue_pending(connecting,
        [&queued_done](std::error_code ec, hpx::parcelset::parcel const&) {
            queued_done.set_value(ec);
        });

    // The pending write owns the sender until its completion. Release our
    // socket before stop() joins and destroys its io_context.
    connection.reset();
    auto const start = std::chrono::steady_clock::now();
    parcelport.stop();
    auto const elapsed = std::chrono::steady_clock::now() - start;
    HPX_TEST(elapsed < std::chrono::seconds(3));
    HPX_TEST(write_result.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready);
    if (write_result.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready)
    {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
        HPX_TEST_EQ(
            write_result.get(), std::make_error_code(std::errc::timed_out));
#else
        HPX_TEST(!write_result.get());
#endif
    }
    HPX_TEST(ack_result.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready);
    if (ack_result.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready)
    {
        HPX_TEST_EQ(
            ack_result.get(), std::make_error_code(std::errc::timed_out));
    }

    HPX_TEST(queued_result.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready);
    if (queued_result.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready)
        HPX_TEST_EQ(
            queued_result.get(), std::make_error_code(std::errc::timed_out));
}

int main(int argc, char** argv)
{
    char const* const argv0 = argc > 0 ? argv[0] : "";
    test_flush(argv0, false);
    test_flush(argv0, true);
    return hpx::util::report_errors();
}
