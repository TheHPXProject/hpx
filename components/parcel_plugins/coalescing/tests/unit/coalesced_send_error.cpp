//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The coalescing message handler takes a parcel once it is in its buffer:
// the parcel layer doesn't throw for it anymore, any later error must reach
// the parcel's write handler instead. This test buffers a parcel whose
// argument fails to serialize. The buffer is sent later (by its timer), and
// preprocessing the parcel throws then. The write handler must get that
// error: parcelhandler::sync_put_parcel waits for the write handler, it would
// wait forever otherwise.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING) &&       \
    defined(HPX_HAVE_PARCEL_COALESCING)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/parcel_coalescing.hpp>
#include <hpx/include/parcelset.hpp>
#include <hpx/include/post.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// An argument that fails to serialize if asked to. Only saving it fails:
// loading never sees a failing one, it isn't sent.
struct failing_argument
{
    bool fail = false;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        if constexpr (std::is_same_v<Archive,
                          hpx::serialization::output_archive>)
        {
            if (fail)
            {
                throw std::runtime_error("failing_argument");
            }
        }
        ar & fail;
    }
};

// The number of parcels the action below has received on this locality.
std::atomic<int> received(0);

void receive(failing_argument const&)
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
// A parcel for receive_action on the locality there.
hpx::parcelset::parcel make_parcel(hpx::id_type const& there, bool fail)
{
    hpx::naming::gid_type dest = there.get_gid();
    hpx::naming::detail::strip_credits_from_gid(dest);

    hpx::parcelset::parcel p(hpx::parcelset::detail::create_parcel::call(
        HPX_MOVE(dest), hpx::naming::address(), receive_action(),
        hpx::launch::async, failing_argument{fail}));
    p.set_source_id(hpx::find_here());
    return p;
}

// Waits up to 10 s until the locality there has received count parcels.
// There is no event to wait for.
void wait_for_received(hpx::id_type const& there, int const count)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (hpx::sync<get_received_action>(there) < count &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST_EQ(hpx::sync<get_received_action>(there), count);
}

void test_buffered_parcel_fails(hpx::id_type const& there)
{
    hpx::parcelset::parcelhandler& ph =
        hpx::get_runtime_distributed().get_parcel_handler();

    // The first parcel of the action creates the coalescing message handler,
    // which starts its interval then: this parcel may be buffered, so it only
    // warms the handler up.
    ph.put_parcel(make_parcel(there, false),
        [](std::error_code const&, hpx::parcelset::parcel const&) {});
    wait_for_received(there, 1);

    // The next parcel goes out right away: the buffer is empty, and the last
    // parcel is longer ago than the coalescing interval.
    hpx::this_thread::sleep_for(std::chrono::milliseconds(1500));
    ph.put_parcel(make_parcel(there, false),
        [](std::error_code const&, hpx::parcelset::parcel const&) {});

    // The next one follows right away, within the interval: it is buffered
    // and sent by the timer. Preprocessing it fails then, and its write
    // handler must get the error, exactly once. The handler is an
    // hpx::function, which is copyable, so the promise it sets and the count
    // of its calls are shared. A second call is counted here: the parcel
    // layer would report an exception from the promise without failing the
    // test.
    auto const handled = std::make_shared<hpx::promise<std::error_code>>();
    auto const calls = std::make_shared<std::atomic<int>>(0);
    hpx::future<std::error_code> f = handled->get_future();
    ph.put_parcel(make_parcel(there, true),
        [handled, calls](
            std::error_code const& ec, hpx::parcelset::parcel const&) {
            if (calls->fetch_add(1, std::memory_order_relaxed) == 0)
            {
                handled->set_value(ec);
            }
        });

    if (f.wait_for(std::chrono::seconds(10)) != hpx::future_status::ready)
    {
        // Without its write handler called, a thread waiting for the parcel
        // (as in parcelhandler::sync_put_parcel) would keep the runtime from
        // stopping: report the failure and leave.
        HPX_TEST_MSG(false, "the write handler wasn't called");
        hpx::util::report_errors();
        std::exit(1);
    }
    HPX_TEST_MSG(static_cast<bool>(f.get()),
        "the write handler of the failing parcel got no error");

    // Only the parcels before it arrived. By then a second call of the
    // handler would have happened as well.
    wait_for_received(there, 2);
    HPX_TEST_EQ(calls->load(std::memory_order_relaxed), 1);

    // The same once more through parcelhandler::sync_put_parcel, which hung
    // before (#8965): it waits for the write handler, and throws the error
    // nobody handled. Again a parcel that goes out right away, then the
    // failing one, buffered.
    hpx::this_thread::sleep_for(std::chrono::milliseconds(1500));
    ph.put_parcel(make_parcel(there, false),
        [](std::error_code const&, hpx::parcelset::parcel const&) {});

    hpx::future<void> synced = hpx::async(
        [&ph, &there]() { ph.sync_put_parcel(make_parcel(there, true)); });
    if (synced.wait_for(std::chrono::seconds(10)) != hpx::future_status::ready)
    {
        HPX_TEST_MSG(false, "sync_put_parcel didn't return");
        hpx::util::report_errors();
        std::exit(1);
    }

    // The error is the exception that kept the parcel from being sent.
    bool caught = false;
    try
    {
        synced.get();
    }
    catch (std::exception const& e)
    {
        caught =
            std::string(e.what()).find("failing_argument") != std::string::npos;
    }
    HPX_TEST_MSG(caught, "sync_put_parcel didn't throw the error");
    wait_for_received(there, 3);

    // Sending works on after the failures. A parcel that holds the error of an
    // earlier attempt doesn't keep it.
    hpx::parcelset::parcel const p = make_parcel(there, false);
    p.set_send_error(std::make_exception_ptr(std::runtime_error("stale")));
    ph.sync_put_parcel(p);
    HPX_TEST(!p.send_error());
    wait_for_received(there, 4);

    // the same for several parcels
    p.set_send_error(std::make_exception_ptr(std::runtime_error("stale")));
    ph.put_parcels({p});
    HPX_TEST(!p.send_error());
    wait_for_received(there, 5);
}

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_remote_localities();
    if (localities.empty())
    {
        std::cout << "this test requires at least two localities\n";
        return hpx::finalize();
    }

    test_buffered_parcel_fails(localities[0]);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // Coalesce up to 50 parcels for up to 1 s: the failing parcel of the test
    // is buffered, and its buffer is sent by the timer.
    hpx::init_params init_args;
    init_args.cfg = {"hpx.parcel.message_handlers=1",
        "hpx.plugins.coalescing_message_handler.num_messages!=50",
        "hpx.plugins.coalescing_message_handler.interval!=1000000"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
