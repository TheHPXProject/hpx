////////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2026 Aneek Das
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
////////////////////////////////////////////////////////////////////////////////

#include <hpx/config/endian.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parcelport_tcp/receiver.hpp>
#include <hpx/serialization/detail/archive_header.hpp>

#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/steady_timer.hpp>
#include <asio/write.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

namespace {

    // The archive's header only (native byte order, flags 0, no zero-copy
    // threshold, no filter), written as the output archive writes it. The
    // parcel count is absent, so decode throws hpx::exception before it can
    // replace the null zero-copy chunk.
    std::array<char, hpx::serialization::detail::archive_header::size>
    archive_prologue_bytes() noexcept
    {
        hpx::serialization::detail::archive_header header;
        header.endian_big = hpx::endian::native == hpx::endian::big;

        std::byte data[hpx::serialization::detail::archive_header::size];
        header.write(data);

        std::array<char, hpx::serialization::detail::archive_header::size>
            bytes{};
        std::memcpy(bytes.data(), data, sizeof(data));
        return bytes;
    }

    auto const archive_prologue = archive_prologue_bytes();

    // Larger than the prologue, so chunk accounting in the archive constructor
    // stays on this chunk. Zero would not take the scratch-buffer path.
    constexpr std::uint64_t zero_copy_chunk_size = 64;

    static_assert(zero_copy_chunk_size > sizeof(archive_prologue));

    template <typename T>
    void append_bytes(std::vector<char>& out, T const& value)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        char const* const first = reinterpret_cast<char const*>(&value);
        out.insert(out.end(), first, first + sizeof(T));
    }

    std::vector<char> null_chunk_message()
    {
        std::uint64_t const archive_size = sizeof(archive_prologue);
        std::uint32_t const num_zero_copy_chunks = 1;
        std::uint32_t const num_non_zero_copy_chunks = 0;
        std::uint64_t const chunk_index = 0;

        std::vector<char> message;
        message.reserve((2 * sizeof(std::uint64_t)) +
            (2 * sizeof(std::uint32_t)) + (2 * sizeof(std::uint64_t)) +
            archive_size + static_cast<std::size_t>(zero_copy_chunk_size));
        append_bytes(message, archive_size);
        append_bytes(message, archive_size);
        append_bytes(message, num_zero_copy_chunks);
        append_bytes(message, num_non_zero_copy_chunks);
        append_bytes(message, chunk_index);
        append_bytes(message, zero_copy_chunk_size);
        message.insert(
            message.end(), archive_prologue.begin(), archive_prologue.end());
        // The remaining zero-copy bytes still have to arrive so the
        // receiver can consume them into scratch buffers and acknowledge.
        message.insert(message.end(),
            static_cast<std::size_t>(zero_copy_chunk_size), '\0');
        return message;
    }

}    // namespace

int main(int argc, char** argv)
{
    char const* const argv0 = argc > 0 ? argv[0] : "";
    // The ini prefix falls back to this pointer when the loader cannot find
    // libhpx. It stays null until something sets it, which hpx::init does.
    hpx::util::set_hpx_prefix("/");
    // get_max_inbound_message_size() looks up this section and throws if it
    // is missing. hpx::init normally creates it from the parcelport ini.
    std::vector<std::string> const tcp_section{"[hpx.parcel.tcp]"};
    hpx::util::runtime_configuration const ini(
        argv0, hpx::runtime_mode::console, tcp_section);
    hpx::threads::policies::callback_notifier const notifier;
    hpx::parcelset::policies::tcp::connection_handler parcelport(ini, notifier);

    ::asio::io_context io;
    ::asio::ip::tcp::acceptor acceptor(
        io, ::asio::ip::tcp::endpoint(::asio::ip::address_v4::loopback(), 0));
    auto connection = std::make_shared<hpx::parcelset::policies::tcp::receiver>(
        io, static_cast<std::uint64_t>(0), parcelport);

    std::error_code received;
    bool called = false;
    ::asio::steady_timer timer(io);
    timer.expires_after(std::chrono::seconds(2));
    timer.async_wait([&io](std::error_code const&) { io.stop(); });

    acceptor.async_accept(connection->socket(), [&](std::error_code const& ec) {
        if (ec)
        {
            received = ec;
            called = true;
            timer.cancel();
            return;
        }

        connection->async_read([&](std::error_code const& read_ec) {
            received = read_ec;
            called = true;
            timer.cancel();
        });
    });

    ::asio::ip::tcp::socket client(io);
    auto const payload =
        std::make_shared<std::vector<char>>(null_chunk_message());
    client.async_connect(
        acceptor.local_endpoint(), [&, payload](std::error_code const& ec) {
            if (ec)
            {
                received = ec;
                called = true;
                timer.cancel();
                return;
            }

            ::asio::async_write(client, ::asio::buffer(*payload),
                [&, payload](std::error_code const& write_ec, std::size_t) {
                    if (write_ec && !called)
                    {
                        received = write_ec;
                        called = true;
                        timer.cancel();
                    }
                });
        });

    io.run();

    HPX_TEST(called);
    if (called)
    {
        // A failed decode no longer closes the connection: the chunk
        // bytes are received into scratch buffers, the message is
        // dropped, and the receive is acknowledged.
        HPX_TEST(!received);
    }

    client.close();
    acceptor.close();
    connection.reset();
    return hpx::util::report_errors();
}
