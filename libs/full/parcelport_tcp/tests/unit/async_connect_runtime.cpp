//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/agas/addressing_service.hpp>
#include <hpx/components_base/component_type.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/io_service.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parcelport_tcp/connection_handler.hpp>

#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

std::uint32_t locality_id()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(locality_id, locality_id_action)

// Hold the test parcelport's only I/O thread while the only HPX worker
// submits a parcel and runs another task. Release I/O from that task: a
// worker that blocks during the connect cannot release it in time.
void test_pending_send(hpx::id_type const& remote,
    hpx::parcelset::locality const& destination, std::error_code expected)
{
    using namespace std::chrono_literals;
    namespace tcp = hpx::parcelset::policies::tcp;
    std::vector<std::string> const config{"[hpx.parcel]", "address = 127.0.0.1",
        "port = 0", "[hpx.parcel.tcp]", "io_pool_size = 1"};
    hpx::util::runtime_configuration const ini(
        "async_connect_runtime", hpx::runtime_mode::console, config);
    hpx::threads::policies::callback_notifier const notifier;
    tcp::connection_handler port(ini, notifier);
    HPX_TEST(port.run(false));
    auto* pool = port.get_thread_pool("parcel-pool-tcp");
    HPX_TEST(pool != nullptr);
    if (pool == nullptr)
        return;

    std::promise<void> entered, release;
    auto started = entered.get_future();
    auto gate = release.get_future();
    ::asio::post(pool->get_io_service(), [&] {
        entered.set_value();
        HPX_TEST(gate.wait_for(5s) == std::future_status::ready);
    });
    started.get();

    hpx::promise<std::error_code> result;
    auto completion = result.get_future();
    auto outgoing = hpx::parcelset::detail::create_parcel::call(
        hpx::naming::gid_type(remote.get_gid()),
        hpx::naming::address(remote.get_gid(),
            hpx::components::to_int(
                hpx::components::component_enum_type::plain_function)),
        locality_id_action{}, hpx::launch::async);
    outgoing.set_source_id(hpx::find_here());
    port.put_parcel(destination, std::move(outgoing),
        [&](std::error_code const& ec, hpx::parcelset::parcel const&) {
            result.set_value(ec);
        });
    hpx::async(hpx::launch::async, [&] { release.set_value(); }).get();
    HPX_TEST(completion.get() == expected);
    port.stop();
}

int hpx_main()
{
    std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
    HPX_TEST_EQ(remote.size(), std::size_t(1));
    if (!remote.empty())
    {
        auto const endpoints = hpx::naming::get_agas_client().resolve_locality(
            remote.front().get_gid());
        HPX_TEST(endpoints && endpoints->contains("tcp"));
        if (endpoints && endpoints->contains("tcp"))
            test_pending_send(remote.front(), endpoints->at("tcp"), {});

        ::asio::io_context io;
        ::asio::ip::tcp::acceptor listener(
            io, {::asio::ip::address_v4::loopback(), 0});
        auto const closed_port = listener.local_endpoint().port();
        listener.close();
        hpx::parcelset::locality const unreachable(
            hpx::parcelset::policies::tcp::locality("127.0.0.1", closed_port));
        test_pending_send(remote.front(), unreachable,
            hpx::make_system_error_code(hpx::error::locality_was_disconnected));
        std::uint32_t const expected =
            hpx::naming::get_locality_id_from_id(remote.front());
        HPX_TEST_EQ(
            hpx::async<locality_id_action>(remote.front()).get(), expected);
    }
    hpx::finalize();
    return hpx::util::report_errors();
}

int main(int argc, char* argv[])
{
    return hpx::init(argc, argv);
}
