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

#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>

#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

int main(int argc, char** argv)
{
    char const* const argv0 = argc > 0 ? argv[0] : "";
    hpx::util::set_hpx_prefix("/");
    std::vector<std::string> const config{"[hpx.parcel]", "address = 127.0.0.1",
        "port = 0", "[hpx.parcel.tcp]", "connect_timeout = 200"};
    hpx::util::runtime_configuration const ini(
        argv0, hpx::runtime_mode::console, config);
    hpx::threads::policies::callback_notifier const notifier;
    hpx::parcelset::policies::tcp::connection_handler parcelport(ini, notifier);
    HPX_TEST(parcelport.run(false));

    ::asio::io_context io;
    ::asio::ip::tcp::acceptor listener(
        io, {::asio::ip::address_v4::loopback(), 0});
    auto const destination =
        hpx::parcelset::locality(hpx::parcelset::policies::tcp::locality(
            std::vector<std::string>{"::1", "127.0.0.1"},
            listener.local_endpoint().port()));

    auto success = std::make_shared<std::promise<bool>>();
    std::future<bool> success_result = success->get_future();
    parcelport.async_create_connection(
        destination, [success](auto connection, std::error_code const ec) {
            success->set_value(connection != nullptr && !ec);
        });
    HPX_TEST(success_result.wait_for(std::chrono::seconds(3)) ==
        std::future_status::ready);
    if (success_result.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready)
    {
        HPX_TEST(success_result.get());
    }

    // A reserved .invalid name cannot be resolved, so this also exercises the
    // asynchronous error callback without waiting through connection retries.
    auto const unresolved_destination =
        hpx::parcelset::locality(hpx::parcelset::policies::tcp::locality(
            "unresolvable.invalid", listener.local_endpoint().port()));
    auto failure =
        std::make_shared<std::promise<std::pair<bool, std::error_code>>>();
    std::future<std::pair<bool, std::error_code>> failure_result =
        failure->get_future();
    parcelport.async_create_connection(unresolved_destination,
        [failure](auto connection, std::error_code const ec) {
            failure->set_value({connection != nullptr, ec});
        });
    HPX_TEST(failure_result.wait_for(std::chrono::seconds(3)) ==
        std::future_status::ready);
    if (failure_result.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready)
    {
        auto const [connected, ec] = failure_result.get();
        HPX_TEST(!connected);
        HPX_TEST(bool(ec));
    }

    // Reserve a port without listening, as a peer does during startup.
    ::asio::ip::tcp::acceptor late_listener(io);
    late_listener.open(::asio::ip::tcp::v4());
    late_listener.bind({::asio::ip::address_v4::loopback(), 0});
    auto const late_destination =
        hpx::parcelset::locality(hpx::parcelset::policies::tcp::locality(
            "127.0.0.1", late_listener.local_endpoint().port()));
    auto late = std::make_shared<std::promise<bool>>();
    auto result = late->get_future();
    parcelport.async_create_connection(
        late_destination, [late](auto connection, std::error_code const ec) {
            late->set_value(connection != nullptr && !ec);
        });
    HPX_TEST(result.wait_for(std::chrono::seconds(1)) ==
        std::future_status::timeout);
    late_listener.listen();
    if (result.wait_for(std::chrono::seconds(5)) == std::future_status::ready)
        HPX_TEST(result.get());
    else
        HPX_TEST_MSG(false, "connect did not finish after the peer started");

    parcelport.stop();
    return hpx::util::report_errors();
}
