//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A coalescing message handler registers callbacks for its performance
// counters and for changes of its configuration, and these stay registered
// when the handler is removed (its locality has left). This test calls them
// after the handler is gone: they must not access it anymore.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING) &&       \
    defined(HPX_HAVE_PARCEL_COALESCING)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/agas.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/parcel_coalescing.hpp>
#include <hpx/include/parcelset.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <ranges>
#include <string>
#include <system_error>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
void receive() {}

// The parcels of this action go through the coalescing message handler.
HPX_DEFINE_PLAIN_ACTION(receive, receive_action);
HPX_REGISTER_ACTION_DECLARATION(receive_action)
HPX_ACTION_USES_MESSAGE_COALESCING(receive_action)
HPX_REGISTER_ACTION(receive_action)

///////////////////////////////////////////////////////////////////////////////
hpx::parcelset::parcel make_parcel(hpx::id_type const& there)
{
    hpx::naming::gid_type dest = there.get_gid();
    hpx::naming::detail::strip_credits_from_gid(dest);

    hpx::parcelset::parcel p(
        hpx::parcelset::detail::create_parcel::call(HPX_MOVE(dest),
            hpx::naming::address(), receive_action(), hpx::launch::async));
    p.set_source_id(hpx::find_here());
    return p;
}

void remove_handlers(hpx::id_type const& there)
{
    hpx::parcelset::parcelhandler& ph =
        hpx::get_runtime_distributed().get_parcel_handler();

    auto const endpoints = hpx::agas::resolve_locality(there.get_gid());
    for (auto const& endpoint : *endpoints | std::views::values)
    {
        ph.remove_handler(endpoint);
    }
}

// A handler that is alive is notified about changes.
void test_change_reaches_handler(hpx::id_type const& there)
{
    hpx::parcelset::parcelhandler& ph =
        hpx::get_runtime_distributed().get_parcel_handler();

    // The first parcel creates the handler, with the interval of 100 us. With
    // an interval of 60 s the next one stays in the buffer.
    ph.sync_put_parcel(make_parcel(there));
    hpx::set_config_entry(
        "hpx.plugins.coalescing_message_handler.interval", "60000000");

    auto const sent = std::make_shared<hpx::promise<void>>();
    hpx::future<void> f = sent->get_future();
    ph.put_parcel(make_parcel(there),
        [sent](std::error_code const&, hpx::parcelset::parcel const&) {
            sent->set_value();
        });
    HPX_TEST(f.wait_for(std::chrono::milliseconds(200)) ==
        hpx::future_status::timeout);

    // The handler sends what is in its buffer when it goes away.
    remove_handlers(there);
    f.get();

    hpx::set_config_entry(
        "hpx.plugins.coalescing_message_handler.interval", "100");
}

void test_removed_handler_callbacks(hpx::id_type const& there)
{
    using hpx::performance_counters::performance_counter;

    hpx::parcelset::parcelhandler& ph =
        hpx::get_runtime_distributed().get_parcel_handler();

    // The first parcel creates the message handler, which registers its
    // callbacks.
    ph.sync_put_parcel(make_parcel(there));

    std::string const locality =
        "{locality#" + std::to_string(hpx::get_locality_id()) + "/total}";
    performance_counter parcels(
        "/coalescing" + locality + "/count/parcels@receive_action");
    performance_counter histogram("/coalescing" + locality +
        "/time/between-parcels-histogram@receive_action,0,1000000,10");
    HPX_TEST_EQ(parcels.get_value<std::int64_t>(hpx::launch::sync), 1);
    histogram.get_counter_values_array(hpx::launch::sync, false);

    remove_handlers(there);

    // The counters refer to the removed handler, which has no values anymore.
    HPX_TEST_EQ(parcels.get_value<std::int64_t>(hpx::launch::sync), 0);
    histogram.get_counter_values_array(hpx::launch::sync, false);

    // Changing the configuration notifies all handlers created so far.
    hpx::set_config_entry(
        "hpx.plugins.coalescing_message_handler.num_messages", "20");
    hpx::set_config_entry(
        "hpx.plugins.coalescing_message_handler.interval", "200");

    // The handlers must not leave anything behind in the configuration that
    // adds up: with many of them, the stack overflowed.
    for (int i = 0; i != 1000; ++i)
    {
        ph.sync_put_parcel(make_parcel(there));
        remove_handlers(there);
    }
    hpx::set_config_entry(
        "hpx.plugins.coalescing_message_handler.interval", "100");
    ph.sync_put_parcel(make_parcel(there));
}

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_remote_localities();
    if (localities.empty())
    {
        std::cout << "this test requires at least two localities\n";
        return hpx::finalize();
    }

    test_removed_handler_callbacks(localities[0]);
    test_change_reaches_handler(localities[0]);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.cfg = {"hpx.parcel.message_handlers=1",
        "hpx.plugins.coalescing_message_handler.interval!=100",
        "hpx.plugins.coalescing_message_handler.allow_background_flush!=0"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
