//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The coalescing message handler accepts a parcel once it is in its buffer:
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

void test_buffered_parcel_fails(hpx::id_type const& there)
{
    hpx::parcelset::parcelhandler& ph =
        hpx::get_runtime_distributed().get_parcel_handler();

    // The first parcel of the action goes out right away: the buffer is
    // empty, and the last parcel (or the start of the message handler) is
    // longer ago than the coalescing interval.
    hpx::this_thread::sleep_for(std::chrono::milliseconds(1500));
    ph.put_parcel(make_parcel(there, false),
        [](std::error_code const&, hpx::parcelset::parcel const&) {});

    // The next one follows right away, within the interval: it is buffered
    // and sent by the timer. Preprocessing it fails then.
    hpx::future<void> f = hpx::async(
        [&ph, &there]() { ph.sync_put_parcel(make_parcel(there, true)); });

    if (f.wait_for(std::chrono::seconds(10)) != hpx::future_status::ready)
    {
        // The thread waiting in sync_put_parcel would keep the runtime from
        // stopping: report the failure and leave.
        HPX_TEST_MSG(false, "sync_put_parcel didn't return");
        hpx::util::report_errors();
        std::exit(1);
    }

    // The write handler of sync_put_parcel ignores the error code, it may
    // also come as an exception
    try
    {
        f.get();
    }
    catch (std::exception const& e)
    {
        HPX_TEST(std::string(e.what()).find("failing_argument") !=
            std::string::npos);
    }

    // Only the first parcel arrived. Give it time, there is no event to wait
    // for.
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (hpx::sync<get_received_action>(there) == 0 &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST_EQ(hpx::sync<get_received_action>(there), 1);

    // Sending works on after the failure.
    ph.sync_put_parcel(make_parcel(there, false));
    auto const deadline2 =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (hpx::sync<get_received_action>(there) == 1 &&
        std::chrono::steady_clock::now() < deadline2)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST_EQ(hpx::sync<get_received_action>(there), 2);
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
    // Coalesce up to 50 parcels for up to 1 s: the second parcel of the test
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
