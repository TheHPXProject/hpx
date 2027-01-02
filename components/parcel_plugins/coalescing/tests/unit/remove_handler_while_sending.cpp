//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parcel layer removes the message handlers of a locality when it is
// disconnected. Other threads may be handing parcels to these handlers at that
// time: a handler has to stay alive until they are done with it. This test
// removes the handlers again and again while several threads send parcels
// through them. The locality stays connected, thus every parcel has to arrive,
// and every write handler has to be called exactly once.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING) &&       \
    defined(HPX_HAVE_PARCEL_COALESCING)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/agas.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/parcel_coalescing.hpp>
#include <hpx/include/parcelset.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <system_error>
#include <vector>

constexpr int num_senders = 4;
constexpr int num_parcels = 5000;    // for each sender

// Every handler that is created anew leaves callbacks for its configuration
// entries behind, which form a chain: don't create too many.
constexpr int num_removals = 40;

///////////////////////////////////////////////////////////////////////////////
// The number of parcels this locality has received.
std::atomic<int> received(0);

void receive()
{
    received.fetch_add(1, std::memory_order_relaxed);
}

// The parcels of this action go through the coalescing message handler.
HPX_DEFINE_PLAIN_ACTION(receive, receive_action);
HPX_REGISTER_ACTION_DECLARATION(receive_action)
HPX_ACTION_USES_MESSAGE_COALESCING(receive_action)
HPX_REGISTER_ACTION(receive_action)

int get_received()
{
    return received.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(get_received, get_received_action)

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

void test_remove_handler_while_sending(hpx::id_type const& there)
{
    hpx::parcelset::parcelhandler& ph =
        hpx::get_runtime_distributed().get_parcel_handler();

    // the write handlers may still run after this function has given up
    // waiting for them
    struct counts
    {
        std::atomic<int> handled{0};
        std::atomic<int> failed{0};
    };
    auto const c = std::make_shared<counts>();

    // Spread the removals evenly over the parcels that are sent.
    std::atomic<int> sent(0);
    hpx::future<void> remover = hpx::async([&] {
        auto const endpoints =
            hpx::naming::get_agas_client().resolve_locality(there.get_gid());
        for (int i = 0; i != num_removals; ++i)
        {
            int const next = i * (num_senders * num_parcels / num_removals);
            hpx::util::yield_while(
                [&] { return sent.load(std::memory_order_relaxed) < next; });
            for (auto const& endpoint : *endpoints)
            {
                ph.remove_handler(endpoint.second);
            }
        }
    });

    std::vector<hpx::future<void>> senders;
    for (int i = 0; i != num_senders; ++i)
    {
        senders.push_back(hpx::async([&ph, &there, &sent, c] {
            for (int k = 0; k != num_parcels; ++k)
            {
                ph.put_parcel(make_parcel(there),
                    [c](std::error_code const& ec,
                        hpx::parcelset::parcel const&) {
                        if (ec)
                        {
                            c->failed.fetch_add(1, std::memory_order_relaxed);
                        }
                        c->handled.fetch_add(1, std::memory_order_relaxed);
                    });
                sent.fetch_add(1, std::memory_order_relaxed);
            }
        }));
    }
    // the remover ends once all parcels were sent
    hpx::wait_all(senders);
    remover.get();

    // There is no event for the arrival of the last parcel. A parcel that was
    // lost never arrives, don't wait forever.
    constexpr int expected = num_senders * num_parcels;
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while ((c->handled.load(std::memory_order_relaxed) < expected ||
               hpx::sync<get_received_action>(there) < expected) &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    HPX_TEST_EQ(c->handled.load(std::memory_order_relaxed), expected);
    HPX_TEST_EQ(c->failed.load(std::memory_order_relaxed), 0);
    HPX_TEST_EQ(hpx::sync<get_received_action>(there), expected);
}

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_remote_localities();
    if (localities.empty())
    {
        std::cout << "this test requires at least two localities\n";
        return hpx::finalize();
    }

    test_remove_handler_while_sending(localities[0]);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // A short interval: the handlers' timers run while the handlers are
    // removed.
    hpx::init_params init_args;
    init_args.cfg = {"hpx.parcel.message_handlers=1",
        "hpx.plugins.coalescing_message_handler.num_messages!=8",
        "hpx.plugins.coalescing_message_handler.interval!=100"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
