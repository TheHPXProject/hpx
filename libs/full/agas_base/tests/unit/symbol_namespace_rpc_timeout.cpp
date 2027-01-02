//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that synchronous requests to a remote symbol namespace don't wait
// for longer than the AGAS RPC timeout (hpx.agas.rpc_timeout).
//
// The test blocks the only worker thread of locality 1, so that its symbol
// namespace can't answer for a while, and issues synchronous requests for
// names that live in the symbol namespace of locality 1 (the '/1/' prefix)
// from locality 0. All of them are expected to time out well before
// locality 1 becomes responsive again, reporting error::future_wait_timed_out
// either through the given error_code or as an exception.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/timing.hpp>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// Block the (only) worker thread of the locality this is executed on, without
// yielding to the HPX scheduler. While this runs, the locality can't execute
// any other HPX thread, in particular it can't handle AGAS requests.
void block_worker_thread(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}
HPX_PLAIN_ACTION(block_worker_thread)

///////////////////////////////////////////////////////////////////////////////
// The RPC timeout used by the test, and for how long locality 1 is blocked.
// All requests below together must time out before locality 1 is unblocked.
constexpr int rpc_timeout_ms = 300;
constexpr int block_duration_ms = 10000;

// The upper limit for a single timed out request: well above the timeout but
// well below the time locality 1 is blocked.
constexpr double max_elapsed = 4 * rpc_timeout_ms / 1000.0;

// the names below live in the symbol namespace of locality 1
std::string const prefix = "/1/symbol_namespace_rpc_timeout/";

///////////////////////////////////////////////////////////////////////////////
// Run the given request, it is expected to time out. The error is expected
// to be reported through the lightweight error_code.
template <typename F>
void test_timeout_ec(char const* what, F&& f)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::chrono::high_resolution_timer timer;

    f(ec);

    double const elapsed = timer.elapsed();
    HPX_TEST_MSG(
        ec.value() == static_cast<int>(hpx::error::future_wait_timed_out),
        what);
    HPX_TEST_MSG(elapsed >= rpc_timeout_ms / 2000.0, what);
    HPX_TEST_MSG(elapsed < max_elapsed, what);
}

// Run the given request, it is expected to time out and to throw an
// hpx::exception.
template <typename F>
void test_timeout_throws(char const* what, F&& f)
{
    bool caught_timeout = false;
    hpx::chrono::high_resolution_timer timer;

    try
    {
        f();
    }
    catch (hpx::exception const& e)
    {
        caught_timeout = e.get_error() == hpx::error::future_wait_timed_out;
    }

    double const elapsed = timer.elapsed();
    HPX_TEST_MSG(caught_timeout, what);
    HPX_TEST_MSG(elapsed < max_elapsed, what);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST(!remotes.empty());
    if (remotes.empty())
    {
        return hpx::finalize();
    }

    hpx::id_type const remote = remotes.front();
    hpx::id_type const here = hpx::find_here();

    // Make sure the symbol namespace of locality 1 is responsive before
    // blocking it (this also tests that the requests work at all).
    {
        std::string const name = prefix + "responsive";
        HPX_TEST(
            hpx::agas::register_name(hpx::launch::sync, name, here.get_gid()));
        HPX_TEST(hpx::agas::resolve_name(hpx::launch::sync, name) == here);
        HPX_TEST(hpx::agas::unregister_name(hpx::launch::sync, name) == here);
    }

    auto const old_timeout = hpx::agas::get_rpc_timeout();
    HPX_TEST(hpx::agas::set_rpc_timeout(hpx::chrono::steady_duration(
        std::chrono::milliseconds(rpc_timeout_ms))));

    // Block the only worker thread of locality 1. Give the action some time
    // to start executing.
    hpx::future<void> blocked =
        hpx::async(block_worker_thread_action(), remote, block_duration_ms);
    hpx::this_thread::sleep_for(std::chrono::milliseconds(500));

    hpx::chrono::high_resolution_timer total;

    // resolve
    test_timeout_ec("resolve_name(ec)", [&](hpx::error_code& ec) {
        hpx::id_type const id =
            hpx::agas::resolve_name(hpx::launch::sync, prefix + "resolve", ec);
        HPX_TEST(id == hpx::invalid_id);
    });
    test_timeout_throws("resolve_name", [&] {
        (void) hpx::agas::resolve_name(hpx::launch::sync, prefix + "resolve");
    });

    // register (raw gid, and id_type)
    test_timeout_ec("register_name(gid, ec)", [&](hpx::error_code& ec) {
        HPX_TEST(!hpx::agas::register_name(
            hpx::launch::sync, prefix + "register_gid", here.get_gid(), ec));
    });
    test_timeout_ec("register_name(id, ec)", [&](hpx::error_code& ec) {
        HPX_TEST(!hpx::agas::register_name(
            hpx::launch::sync, prefix + "register_id", here, ec));
    });
    test_timeout_throws("register_name(id)", [&] {
        (void) hpx::agas::register_name(
            hpx::launch::sync, prefix + "register_id_throws", here);
    });

    // unregister
    test_timeout_ec("unregister_name(ec)", [&](hpx::error_code& ec) {
        hpx::id_type const id = hpx::agas::unregister_name(
            hpx::launch::sync, prefix + "unregister", ec);
        HPX_TEST(id == hpx::invalid_id);
    });

    // all of the above must have been finished while locality 1 was blocked
    HPX_TEST_LT(total.elapsed(), (block_duration_ms - 1000) / 1000.0);

    // wait for locality 1 to become responsive again
    blocked.get();
    hpx::agas::set_rpc_timeout(old_timeout);

    // The timed out register requests have been executed by locality 1 in the
    // meantime, clean up.
    for (char const* name :
        {"register_gid", "register_id", "register_id_throws"})
    {
        hpx::agas::unregister_name(hpx::launch::sync, prefix + name);
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
