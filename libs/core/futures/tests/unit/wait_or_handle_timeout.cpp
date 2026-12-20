//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Tests hpx::wait_or_handle_timeout, in particular a timeout reported through
// a non-throwing error_code: the call has to return after the timeout instead
// of waiting for the future, and has to keep the timeout error.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <string>
#include <type_traits>

using namespace std::chrono_literals;

///////////////////////////////////////////////////////////////////////////////
// A ready future is returned as is, through both forms
void test_ready()
{
    HPX_TEST_EQ(hpx::wait_or_handle_timeout(
                    hpx::make_ready_future(42), "test_ready", 1s),
        42);

    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST_EQ(hpx::wait_or_handle_timeout(
                    hpx::make_ready_future(43), "test_ready", 1s, ec),
        43);
    HPX_TEST(!ec);

    hpx::wait_or_handle_timeout(hpx::make_ready_future(), "test_ready", 1s);
}

// A future that never becomes ready throws future_wait_timed_out
void test_timeout_throws()
{
    hpx::promise<int> p;
    bool caught = false;
    try
    {
        hpx::wait_or_handle_timeout(
            p.get_future(), "test_timeout_throws", 50ms);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::future_wait_timed_out;
    }
    HPX_TEST(caught);

    // fulfill the promise, it would report a broken promise otherwise
    p.set_value(0);
}

// With a non-throwing error_code, a timeout returns the default value and
// reports future_wait_timed_out, without waiting for the future
template <typename T>
void test_timeout_error_code()
{
    hpx::promise<T> p;
    hpx::error_code ec(hpx::throwmode::lightweight);

    auto const start = std::chrono::steady_clock::now();
    if constexpr (std::is_void_v<T>)
    {
        hpx::wait_or_handle_timeout(
            p.get_future(), "test_timeout_error_code", 50ms, ec);
        p.set_value();
    }
    else
    {
        T const result = hpx::wait_or_handle_timeout(
            p.get_future(), "test_timeout_error_code", 50ms, ec);
        HPX_TEST(result == T());
        p.set_value(T());
    }
    auto const elapsed = std::chrono::steady_clock::now() - start;

    HPX_TEST(ec);
    HPX_TEST_EQ(
        ec.value(), static_cast<int>(hpx::error::future_wait_timed_out));

    // generous: only a call that waits for the future takes much longer (it
    // would block forever)
    HPX_TEST(elapsed < 10s);
}

// An error held by the future is reported through the error_code as well
void test_exceptional_error_code()
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    int const result = hpx::wait_or_handle_timeout(
        hpx::make_exceptional_future<int>(hpx::exception(
            hpx::error::bad_parameter, "test_exceptional_error_code")),
        "test_exceptional_error_code", 1s, ec);

    HPX_TEST_EQ(result, 0);
    HPX_TEST(ec);
    HPX_TEST_EQ(ec.value(), static_cast<int>(hpx::error::bad_parameter));
}

///////////////////////////////////////////////////////////////////////////////
// A named future passed with HPX_MOVE is consumed also if the wait times out,
// whether the timeout is reported through an error_code or thrown
void test_timeout_consumes_named_future()
{
    {
        hpx::promise<int> p;
        hpx::future<int> f = p.get_future();
        hpx::error_code ec(hpx::throwmode::lightweight);

        [[maybe_unused]] int const result = hpx::wait_or_handle_timeout(
            HPX_MOVE(f), "test_timeout_consumes_named_future", 50ms, ec);
        HPX_TEST(ec);
        HPX_TEST(!f.valid());    // NOLINT(bugprone-use-after-move)

        p.set_value(0);
    }

    {
        hpx::promise<int> p;
        hpx::future<int> f = p.get_future();
        try
        {
            hpx::wait_or_handle_timeout(
                HPX_MOVE(f), "test_timeout_consumes_named_future", 50ms);
            HPX_TEST(false);
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
        catch (hpx::exception const&)
        {
            // expected, see test_timeout_throws()
        }
        HPX_TEST(!f.valid());    // NOLINT(bugprone-use-after-move)

        p.set_value(0);
    }
}

int hpx_main()
{
    test_ready();
    test_timeout_throws();
    test_timeout_error_code<int>();
    test_timeout_error_code<std::string>();
    test_timeout_error_code<void>();
    test_exceptional_error_code();
    test_timeout_consumes_named_future();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
