//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Once the runtime runs, a connect that is refused means the destination is
// gone: the TCP parcelport retries it for a short time only. This test checks
// that this holds on threads that aren't HPX threads, too. A continuation
// that runs on an I/O thread when a send failed may send again to a locality
// that was just killed. The connect for that send used to be retried up to
// HPX_MAX_NETWORK_RETRIES times there, sleeping in between, which blocked
// the I/O thread for up to 100 s (HPX_NETWORK_RETRIES_SLEEP ms each).
//
// The destination is a port on this host that nothing listens on, and the
// connect is made directly, as the parcelport makes it for a send.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP) &&        \
    !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/parcelport_tcp/connection_handler.hpp>
#include <hpx/parcelport_tcp/locality.hpp>

#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>

#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <system_error>

using hpx::parcelset::policies::tcp::connection_handler;

namespace {

    // Well below the up to 100 s of the long retries, and well above the
    // short ones (5 attempts, at least 500 ms) on a busy machine.
    constexpr std::chrono::seconds time_limit{20};

    // A port on this host that refuses connects: a socket is bound to it
    // but doesn't listen. It keeps the port taken as long as it lives, so
    // that a connect can't get the port as its own source port (and connect
    // to itself), and nothing else can listen on it meanwhile.
    class refusing_port
    {
    public:
        refusing_port()
          : socket_(io_)
        {
            socket_.open(asio::ip::tcp::v4());
            socket_.bind(asio::ip::tcp::endpoint(
                asio::ip::make_address("127.0.0.1"), 0));
        }

        std::uint16_t port() const
        {
            return socket_.local_endpoint().port();
        }

    private:
        asio::io_context io_;
        asio::ip::tcp::socket socket_;
    };

    // How long the probe below waits for the answer to its connect: a host
    // that refuses it answers right away.
    constexpr std::chrono::seconds probe_limit{2};

    // What this host does with a connect to the refusing port, tried with a
    // plain connect before the parcelport's: connection_refused if it
    // refuses it, as the test needs, else the error the connect failed with,
    // timed_out if there was no answer within probe_limit, or success if it
    // connected. Some hosts drop connects to a port that nothing listens on
    // instead of refusing them, for instance macOS with net.inet.tcp.blackhole
    // set. There the parcelport's connect isn't refused either, but retried
    // until all its attempts timed out, which says nothing about the retries
    // this test checks.
    std::error_code probe_refusing_port(std::uint16_t const port)
    {
        asio::io_context io;
        asio::ip::tcp::socket socket(io);

        std::error_code result = asio::error::timed_out;
        socket.async_connect(
            asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), port),
            [&](std::error_code const& ec) { result = ec; });

        // runs the handler if the connect ends in time; the socket is closed
        // when this returns, which ends a connect that is still pending
        io.run_for(probe_limit);
        return result;
    }

    // What a connect returned, and how long it took
    struct connect_result
    {
        bool connected = false;
        hpx::error error = hpx::error::success;
        std::chrono::steady_clock::duration took{};
        bool on_hpx_thread = false;
    };

    connect_result connect(
        connection_handler& pp, hpx::parcelset::locality const& destination)
    {
        connect_result result;
        result.on_hpx_thread = hpx::threads::get_self_ptr() != nullptr;

        auto const start = std::chrono::steady_clock::now();
        hpx::error_code ec(hpx::throwmode::lightweight);
        result.connected = pp.create_connection(destination, ec) != nullptr;
        result.took = std::chrono::steady_clock::now() - start;
        result.error = ec ? hpx::get_error(ec) : hpx::error::success;
        return result;
    }

    // A refused connect must fail with the error of a lost locality, and soon
    // (not named check: macOS defines a macro of that name)
    void check_refused(connect_result const& result)
    {
        HPX_TEST(!result.connected);
        HPX_TEST_EQ(result.error, hpx::error::locality_was_disconnected);
        // in milliseconds: HPX_TEST_LT prints its operands if it fails, and
        // not every standard library can print a duration (C++20)
        HPX_TEST_LT(
            std::chrono::duration_cast<std::chrono::milliseconds>(result.took)
                .count(),
            std::chrono::milliseconds(time_limit).count());
    }
}    // namespace

#if defined(HPX_HAVE_IO_POOL)
// on an OS thread of the runtime that isn't an HPX thread (the I/O pool's)
void test_refused_connect_on_io_thread(
    connection_handler& pp, hpx::parcelset::locality const& destination)
{
    hpx::util::io_service_pool* io_pool = hpx::get_thread_pool("io-pool");
    HPX_TEST(io_pool != nullptr);
    if (io_pool == nullptr)
    {
        return;
    }

    hpx::promise<connect_result> promise;
    hpx::future<connect_result> f = promise.get_future();
    // An exception is handed on as well: else f.get() would wait for ever,
    // or the exception would end the I/O thread.
    asio::post(io_pool->get_io_service(), [&] {
        try
        {
            promise.set_value(connect(pp, destination));
        }
        catch (...)
        {
            promise.set_exception(std::current_exception());
        }
    });

    connect_result const result = f.get();
    HPX_TEST(!result.on_hpx_thread);
    check_refused(result);
}
#endif

// on an HPX thread, where the retries were short already
void test_refused_connect_on_hpx_thread(
    connection_handler& pp, hpx::parcelset::locality const& destination)
{
    connect_result const result = connect(pp, destination);
    HPX_TEST(result.on_hpx_thread);
    check_refused(result);
}

int hpx_main()
{
    std::shared_ptr<connection_handler> const pp =
        std::dynamic_pointer_cast<connection_handler>(
            hpx::get_runtime_distributed()
                .get_parcel_handler()
                .get_bootstrap_parcelport());
    HPX_TEST(pp != nullptr);
    if (pp != nullptr)
    {
        // taken until both connects are done
        refusing_port const refusing;
        hpx::parcelset::locality const destination(
            hpx::parcelset::policies::tcp::locality(
                "127.0.0.1", refusing.port()));

        // nothing to check on a host that doesn't refuse the connect, see
        // probe_refusing_port
        if (std::error_code const probed = probe_refusing_port(refusing.port());
            probed != asio::error::connection_refused)
        {
            std::cout << "skipped: a connect to port " << refusing.port()
                      << " isn't refused on this host (" << probed.message()
                      << ")" << std::endl;
            return hpx::finalize();
        }

        // what is being tested, so that a test that hangs shows where
#if defined(HPX_HAVE_IO_POOL)
        std::cout << "connecting to refusing port " << refusing.port()
                  << " on an I/O thread" << std::endl;
        test_refused_connect_on_io_thread(*pp, destination);
#endif
        std::cout << "connecting to refusing port " << refusing.port()
                  << " on an HPX thread" << std::endl;
        test_refused_connect_on_hpx_thread(*pp, destination);
        std::cout << "done" << std::endl;
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
