//  Copyright (c) 2026 Shikha Bhadoria
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that TCP parcelport teardown (stop()) bounds its flush when a peer
// accepts connections but never reads from its sockets or sends acks.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parcelport_tcp/connection_handler.hpp>
#include <hpx/parcelport_tcp/locality.hpp>

#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>

#if defined(__linux__)
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

void frozen_peer_noop(std::vector<char> const&) {}
HPX_PLAIN_ACTION(frozen_peer_noop, frozen_peer_noop_action)

namespace {

    hpx::parcelset::parcel make_parcel(std::size_t payload_bytes)
    {
        std::vector<char> data(payload_bytes, 'x');
        hpx::naming::gid_type dest = hpx::naming::get_gid_from_locality_id(1);
        hpx::naming::address addr;
        hpx::parcelset::parcel p(
            hpx::parcelset::detail::create_parcel::call(std::move(dest),
                std::move(addr), frozen_peer_noop_action(), std::move(data)));
        p.set_source_id(hpx::find_here());
        p.size() = payload_bytes;
        return p;
    }

    bool is_expected_abort_error(std::error_code const& ec) noexcept
    {
        return ec.value() ==
            static_cast<int>(hpx::error::locality_was_disconnected) ||
            ec.value() == static_cast<int>(hpx::error::network_error);
    }

    // A peer that accepts TCP connections and holds the sockets open without
    // reading from them or sending acknowledgement bytes.
    struct frozen_tcp_peer
    {
        frozen_tcp_peer()
          : work_guard_(::asio::make_work_guard(io_))
          , acceptor_(io_,
                ::asio::ip::tcp::endpoint(
                    ::asio::ip::address_v4::loopback(), 0))
        {
            start_accept();
            thread_ = std::thread([this]() { io_.run(); });
        }

        ~frozen_tcp_peer()
        {
            stop();
        }

        std::uint16_t port() const
        {
            return acceptor_.local_endpoint().port();
        }

        std::size_t accepted_count() const noexcept
        {
            return accepted_.load(std::memory_order_acquire);
        }

        void stop()
        {
            if (stopped_.exchange(true))
            {
                return;
            }

            work_guard_.reset();
            io_.stop();
            if (thread_.joinable())
            {
                thread_.join();
            }

            std::error_code ec;
            // NOLINTNEXTLINE(bugprone-unused-return-value)
            acceptor_.close(ec);
            {
                std::lock_guard<std::mutex> l(mtx_);
                for (auto& s : sockets_)
                {
                    // NOLINTBEGIN(bugprone-unused-return-value)
                    s->shutdown(::asio::ip::tcp::socket::shutdown_both, ec);
                    s->close(ec);
                    // NOLINTEND(bugprone-unused-return-value)
                }
                sockets_.clear();
            }
        }

    private:
        void start_accept()
        {
            auto sock = std::make_shared<::asio::ip::tcp::socket>(io_);
            acceptor_.async_accept(*sock, [this, sock](std::error_code ec) {
                if (ec)
                {
                    return;
                }
                {
                    std::lock_guard<std::mutex> l(mtx_);
                    sockets_.push_back(sock);
                }
                accepted_.fetch_add(1, std::memory_order_release);
                start_accept();
            });
        }

        ::asio::io_context io_;
        ::asio::executor_work_guard<::asio::io_context::executor_type>
            work_guard_;
        ::asio::ip::tcp::acceptor acceptor_;
        std::mutex mtx_;
        std::vector<std::shared_ptr<::asio::ip::tcp::socket>> sockets_;
        std::atomic<std::size_t> accepted_{0};
        std::atomic<bool> stopped_{false};
        std::thread thread_;
    };

    void test_flush_timeout_with_frozen_peer()
    {
        frozen_tcp_peer peer;

        std::vector<std::string> const cfg = {
            "[hpx.parcel]",
            "address = 127.0.0.1",
            "port = 0",
            "flush_timeout = 200",
            "max_connections = 4",
            "max_connections_per_locality = 2",
            "[hpx.parcel.tcp]",
            "enable = 1",
            "io_pool_size = 1",
            "max_connections = 4",
            "max_connections_per_locality = 2",
        };

        hpx::util::runtime_configuration const ini(
            "", hpx::runtime_mode::console, cfg);
        hpx::threads::policies::callback_notifier const notifier;
        hpx::parcelset::policies::tcp::connection_handler pp(ini, notifier);
        HPX_TEST(pp.run(false));

        hpx::parcelset::locality const dest(
            hpx::parcelset::policies::tcp::locality("127.0.0.1", peer.port()));

        constexpr std::size_t num_parcels = 4;
        std::atomic<std::size_t> completed{0};
        std::atomic<std::size_t> failed{0};
        std::atomic<std::size_t> unexpected_errors{0};

        for (std::size_t i = 0; i != num_parcels; ++i)
        {
            pp.put_parcel(dest, make_parcel(64),
                [&](std::error_code const& ec, hpx::parcelset::parcel const&) {
                    if (ec)
                    {
                        failed.fetch_add(1, std::memory_order_relaxed);
                        if (!is_expected_abort_error(ec))
                        {
                            unexpected_errors.fetch_add(
                                1, std::memory_order_relaxed);
                        }
                    }
                    completed.fetch_add(1, std::memory_order_release);
                });
        }

        // Wait until both allowed connections to the frozen peer are active
        // (stuck waiting for ack) and the remaining parcels are queued.
        auto const wait_deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (peer.accepted_count() < 2 &&
            std::chrono::steady_clock::now() < wait_deadline)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        HPX_TEST_LTE(std::size_t(2), peer.accepted_count());

        auto const t0 = std::chrono::steady_clock::now();
        pp.stop(true);
        auto const elapsed = std::chrono::steady_clock::now() - t0;

        // Teardown must flush up to the configured deadline (~200 ms) and then
        // return in bounded time instead of hanging indefinitely.
        HPX_TEST(elapsed >= std::chrono::milliseconds(150));
        HPX_TEST(elapsed < std::chrono::seconds(10));

        // Every parcel's handler must have been invoked; at least the queued
        // parcels behind the full connection cache must report an abort error.
        HPX_TEST_EQ(completed.load(std::memory_order_acquire), num_parcels);
        HPX_TEST_LTE(std::size_t(2), failed.load(std::memory_order_acquire));
        HPX_TEST_EQ(
            unexpected_errors.load(std::memory_order_acquire), std::size_t(0));

        peer.stop();
    }

    void test_flush_timeout_per_parcelport_override()
    {
        frozen_tcp_peer peer;

        // Global flush_timeout is large, but the TCP-specific setting bounds
        // teardown to 150 ms.
        std::vector<std::string> const cfg = {
            "[hpx.parcel]",
            "address = 127.0.0.1",
            "port = 0",
            "flush_timeout = 60000",
            "max_connections = 4",
            "max_connections_per_locality = 2",
            "[hpx.parcel.tcp]",
            "enable = 1",
            "io_pool_size = 1",
            "max_connections = 4",
            "max_connections_per_locality = 2",
            "flush_timeout = 150",
        };

        hpx::util::runtime_configuration const ini(
            "", hpx::runtime_mode::console, cfg);
        hpx::threads::policies::callback_notifier const notifier;
        hpx::parcelset::policies::tcp::connection_handler pp(ini, notifier);
        HPX_TEST(pp.run(false));

        hpx::parcelset::locality const dest(
            hpx::parcelset::policies::tcp::locality("127.0.0.1", peer.port()));

        std::atomic<std::size_t> completed{0};
        std::atomic<std::size_t> unexpected_errors{0};

        pp.put_parcel(dest, make_parcel(64),
            [&](std::error_code const& ec, hpx::parcelset::parcel const&) {
                if (ec && !is_expected_abort_error(ec))
                {
                    unexpected_errors.fetch_add(1, std::memory_order_relaxed);
                }
                completed.fetch_add(1, std::memory_order_release);
            });

        auto const wait_deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (peer.accepted_count() < 1 &&
            std::chrono::steady_clock::now() < wait_deadline)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        HPX_TEST_LTE(std::size_t(1), peer.accepted_count());

        auto const t0 = std::chrono::steady_clock::now();
        pp.stop(true);
        auto const elapsed = std::chrono::steady_clock::now() - t0;

        HPX_TEST(elapsed >= std::chrono::milliseconds(100));
        HPX_TEST(elapsed < std::chrono::seconds(10));
        HPX_TEST_EQ(completed.load(std::memory_order_acquire), std::size_t(1));
        HPX_TEST_EQ(
            unexpected_errors.load(std::memory_order_acquire), std::size_t(0));

        peer.stop();
    }

#if defined(__linux__)
    void test_flush_timeout_with_stalled_connect()
    {
        int const srv = ::socket(AF_INET, SOCK_STREAM, 0);
        HPX_TEST_NEQ(srv, -1);
        if (srv == -1)
        {
            return;
        }

        ::sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        HPX_TEST_EQ(
            ::bind(srv, reinterpret_cast<::sockaddr*>(&addr), sizeof(addr)), 0);
        ::socklen_t alen = sizeof(addr);
        HPX_TEST_EQ(
            ::getsockname(srv, reinterpret_cast<::sockaddr*>(&addr), &alen), 0);
        HPX_TEST_EQ(::listen(srv, 1), 0);

        // Saturate the accept queue without calling accept() so subsequent
        // connect() calls stay pending in EINPROGRESS.
        std::vector<int> fillers;
        bool backlog_saturated = false;
        for (int i = 0; i != 64; ++i)
        {
            int const c = ::socket(AF_INET, SOCK_STREAM, 0);
            if (c == -1)
            {
                break;
            }
            int const fl = ::fcntl(c, F_GETFL, 0);
            if (fl >= 0)
            {
                ::fcntl(c, F_SETFL, fl | O_NONBLOCK);
            }
            int const r = ::connect(
                c, reinterpret_cast<::sockaddr*>(&addr), sizeof(addr));
            if (r == 0)
            {
                fillers.push_back(c);
                continue;
            }
            ::pollfd pfd{};
            pfd.fd = c;
            pfd.events = POLLOUT;
            if (::poll(&pfd, 1, 30) > 0)
            {
                fillers.push_back(c);
                continue;
            }
            ::close(c);
            backlog_saturated = true;
            break;
        }

        if (backlog_saturated)
        {
            std::uint16_t const port = ntohs(addr.sin_port);
            std::vector<std::string> const cfg = {
                "[hpx.parcel]",
                "address = 127.0.0.1",
                "port = 0",
                "flush_timeout = 200",
                "max_connections = 4",
                "max_connections_per_locality = 2",
                "[hpx.parcel.tcp]",
                "enable = 1",
                "io_pool_size = 1",
                "max_connections = 4",
                "max_connections_per_locality = 2",
            };

            hpx::util::runtime_configuration const ini(
                "", hpx::runtime_mode::console, cfg);
            hpx::threads::policies::callback_notifier const notifier;
            hpx::parcelset::policies::tcp::connection_handler pp(ini, notifier);
            HPX_TEST(pp.run(false));

            hpx::parcelset::locality const dest(
                hpx::parcelset::policies::tcp::locality("127.0.0.1", port));

            std::atomic<bool> send_started{false};
            std::atomic<std::size_t> completed{0};
            std::atomic<std::size_t> failed{0};
            std::atomic<std::size_t> unexpected_errors{0};

            auto send_fut = hpx::async([&]() {
                send_started.store(true, std::memory_order_release);
                pp.put_parcel(dest, make_parcel(64),
                    [&](std::error_code const& ec,
                        hpx::parcelset::parcel const&) {
                        if (ec)
                        {
                            failed.fetch_add(1, std::memory_order_relaxed);
                            if (!is_expected_abort_error(ec))
                            {
                                unexpected_errors.fetch_add(
                                    1, std::memory_order_relaxed);
                            }
                        }
                        completed.fetch_add(1, std::memory_order_release);
                    });
            });

            // Wait until the send task has enqueued the parcel and entered the
            // connection path before starting teardown.
            auto const wait_deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while ((!send_started.load(std::memory_order_acquire) ||
                       pp.get_pending_parcels_count(false) == 0) &&
                std::chrono::steady_clock::now() < wait_deadline)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            HPX_TEST(send_started.load(std::memory_order_acquire));
            HPX_TEST_LT(std::int64_t(0), pp.get_pending_parcels_count(false));
            hpx::this_thread::sleep_for(std::chrono::milliseconds(50));

            auto const t0 = std::chrono::steady_clock::now();
            pp.stop(true);
            auto const elapsed = std::chrono::steady_clock::now() - t0;

            send_fut.get();

            HPX_TEST(elapsed >= std::chrono::milliseconds(150));
            HPX_TEST(elapsed < std::chrono::seconds(10));
            HPX_TEST_EQ(
                completed.load(std::memory_order_acquire), std::size_t(1));
            HPX_TEST_EQ(failed.load(std::memory_order_acquire), std::size_t(1));
            HPX_TEST_EQ(unexpected_errors.load(std::memory_order_acquire),
                std::size_t(0));
        }

        for (int const fd : fillers)
        {
            ::close(fd);
        }
        ::close(srv);
    }
#endif
}    // namespace

int hpx_main()
{
    test_flush_timeout_with_frozen_peer();
    test_flush_timeout_per_parcelport_override();
#if defined(__linux__)
    test_flush_timeout_with_stalled_connect();
#endif
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.cfg = {"hpx.parcel.tcp.enable=1"};
    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
#endif
