//  Copyright (c) 2016-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/lcos_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <numeric>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
void sum(std::vector<int> const& s, hpx::lcos::local::channel<int> c)
{
    c.set(std::accumulate(s.begin(), s.end(), 0));    // send sum to channel
}

void calculate_sum()
{
    std::vector<int> s = {7, 2, 8, -9, 4, 0};
    hpx::lcos::local::channel<int> c;

    hpx::post(&sum,
        std::vector<int>(
            s.begin(), s.begin() + static_cast<std::ptrdiff_t>(s.size() / 2)),
        c);
    hpx::post(&sum,
        std::vector<int>(
            s.begin() + static_cast<std::ptrdiff_t>(s.size() / 2), s.end()),
        c);

    int x = c.get(hpx::launch::sync);    // receive from c
    int y = c.get(hpx::launch::sync);

    int expected = std::accumulate(s.begin(), s.end(), 0);
    HPX_TEST_EQ(expected, x + y);
}

///////////////////////////////////////////////////////////////////////////////
void ping(
    hpx::lcos::local::send_channel<std::string> pings, std::string const& msg)
{
    pings.set(msg);
}

void pong(hpx::lcos::local::receive_channel<std::string> pings,
    hpx::lcos::local::send_channel<std::string> pongs)
{
    std::string msg = pings.get(hpx::launch::sync);
    pongs.set(msg);
}

void pingpong()
{
    hpx::lcos::local::channel<std::string> pings;
    hpx::lcos::local::channel<std::string> pongs;

    ping(pings, "passed message");
    pong(pings, pongs);

    std::string result = pongs.get(hpx::launch::sync);
    HPX_TEST_EQ(std::string("passed message"), result);
}

void pingpong1()
{
    hpx::lcos::local::one_element_channel<std::string> pings;
    hpx::lcos::local::one_element_channel<std::string> pongs;

    for (int i = 0; i != 10; ++i)
    {
        ping(pings, "passed message");
        pong(pings, pongs);

        std::string result = pongs.get(hpx::launch::sync);
        HPX_TEST_EQ(std::string("passed message"), result);
    }
}

///////////////////////////////////////////////////////////////////////////////
void ping_void(hpx::lcos::local::send_channel<> pings)
{
    pings.set();
}

void pong_void(hpx::lcos::local::receive_channel<> pings,
    hpx::lcos::local::send_channel<> pongs, bool& pingponged)
{
    pings.get(hpx::launch::sync);
    pongs.set();

    HPX_TEST(!pingponged);
    pingponged = true;
}

void pingpong_void()
{
    hpx::lcos::local::channel<> pings;
    hpx::lcos::local::channel<> pongs;

    bool pingponged = false;

    ping_void(pings);
    pong_void(pings, pongs, pingponged);

    pongs.get(hpx::launch::sync);
    HPX_TEST(pingponged);
}

void pingpong_void1()
{
    hpx::lcos::local::one_element_channel<> pings;
    hpx::lcos::local::one_element_channel<> pongs;

    for (int i = 0; i != 10; ++i)
    {
        bool pingponged = false;

        ping_void(pings);
        pong_void(pings, pongs, pingponged);

        pongs.get(hpx::launch::sync);
        HPX_TEST(pingponged);
    }
}

///////////////////////////////////////////////////////////////////////////////
void dispatch_work()
{
    hpx::lcos::local::channel<int> jobs;
    hpx::lcos::local::channel<> done;

    std::atomic<int> received_jobs(0);
    std::atomic<bool> was_closed(false);

    hpx::post([jobs, done, &received_jobs, &was_closed]() mutable {
        while (true)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            int next = jobs.get(hpx::launch::sync, ec);
            (void) next;
            if (!ec)
            {
                ++received_jobs;
            }
            else
            {
                was_closed = true;
                done.set();
                break;
            }
        }
    });

    for (int j = 1; j <= 3; ++j)
    {
        jobs.set(j);
    }

    jobs.close();
    done.get(hpx::launch::sync);

    HPX_TEST_EQ(received_jobs.load(), 3);
    HPX_TEST(was_closed.load());
}

///////////////////////////////////////////////////////////////////////////////
void channel_range()
{
    std::atomic<int> received_elements(0);

    hpx::lcos::local::channel<std::string> queue;
    queue.set("one");
    queue.set("two");
    queue.set("three");
    queue.close();

    for (auto const& elem : queue)
    {
        (void) elem;
        ++received_elements;
    }

    HPX_TEST_EQ(received_elements.load(), 3);
}

void channel_range_void()
{
    std::atomic<int> received_elements(0);

    hpx::lcos::local::channel<> queue;
    queue.set();
    queue.set();
    queue.set();
    queue.close();

    for (auto const& elem : queue)
    {
        (void) elem;
        ++received_elements;
    }

    HPX_TEST_EQ(received_elements.load(), 3);
}

// The loop also ends if the channel is closed while the loop waits for the next
// element. Returns whether the loop was waiting when the channel was closed.
template <typename Channel>
bool try_channel_range_close_while_waiting()
{
    Channel queue;
    std::atomic<int> received_elements(0);
    std::atomic<bool> threw(false);

    hpx::future<void> consumer = hpx::async([&]() {
        try
        {
            for (auto const& elem : queue)
            {
                (void) elem;
                ++received_elements;
            }
        }
        catch (hpx::exception const&)
        {
            threw = true;
        }
    });

    for (int i = 0; i != 3; ++i)
    {
        if constexpr (std::is_same_v<Channel, hpx::lcos::local::channel<>>)
        {
            queue.set();
        }
        else
        {
            queue.set(i);
        }

        // the next element is set only after this one was received; don't wait
        // forever if the loop has ended early
        while (received_elements != i + 1 && !consumer.is_ready())
        {
            hpx::this_thread::yield();
        }
        HPX_TEST_EQ(received_elements.load(), i + 1);
    }

    // let the loop wait for an element that never comes
    hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::size_t const cancelled = queue.close();
    consumer.get();

    HPX_TEST_EQ(received_elements.load(), 3);
    HPX_TEST(!threw);

    return cancelled != 0;
}

template <typename Channel>
void channel_range_close_while_waiting()
{
    // The loop may not have reached the wait yet when the channel is closed,
    // try again with a new channel then.
    bool closed_while_waiting = false;
    for (int i = 0; i != 100 && !closed_while_waiting; ++i)
    {
        closed_while_waiting = try_channel_range_close_while_waiting<Channel>();
    }
    HPX_TEST(closed_while_waiting);
}

///////////////////////////////////////////////////////////////////////////////
void deadlock_test()
{
    bool caught_exception = false;
    try
    {
        hpx::lcos::local::channel<int> c;
        int value = c.get(hpx::launch::sync);
        HPX_TEST(false);
        (void) value;
    }
    catch (hpx::exception const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

void closed_channel_get()
{
    bool caught_exception = false;
    try
    {
        hpx::lcos::local::channel<int> c;
        c.close();

        int value = c.get(hpx::launch::sync);
        HPX_TEST(false);
        (void) value;
    }
    catch (hpx::exception const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

void closed_channel_get_generation()
{
    bool caught_exception = false;
    try
    {
        hpx::lcos::local::channel<int> c;
        c.set(42, 122);    // setting value for generation 122
        c.close();

        HPX_TEST_EQ(c.get(hpx::launch::sync, 122), 42);

        int value =
            c.get(hpx::launch::sync, 123);    // asking for generation 123
        HPX_TEST(false);
        (void) value;
    }
    catch (hpx::exception const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

void closed_channel_set()
{
    bool caught_exception = false;
    try
    {
        hpx::lcos::local::channel<int> c;
        c.close();

        c.set(42);
        HPX_TEST(false);
    }
    catch (hpx::exception const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

///////////////////////////////////////////////////////////////////////////////
void deadlock_test1()
{
    bool caught_exception = false;
    try
    {
        hpx::lcos::local::one_element_channel<int> c;
        int value = c.get(hpx::launch::sync);
        HPX_TEST(false);
        (void) value;
    }
    catch (hpx::exception const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

void closed_channel_get1()
{
    bool caught_exception = false;
    try
    {
        hpx::lcos::local::one_element_channel<int> c;
        c.close();

        int value = c.get(hpx::launch::sync);
        HPX_TEST(false);
        (void) value;
    }
    catch (hpx::exception const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

void closed_channel_set1()
{
    bool caught_exception = false;
    try
    {
        hpx::lcos::local::one_element_channel<int> c;
        c.close();

        c.set(42);
        HPX_TEST(false);
    }
    catch (hpx::exception const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

void closed_one_element_channel_pending_get()
{
    hpx::lcos::local::one_element_channel<int> c;

    auto f = c.get();
    c.close();
    HPX_TEST(f.wait_for(std::chrono::seconds(1)) == hpx::future_status::ready);
    HPX_TEST(f.has_exception());
}

void closed_one_element_channel_pending_set()
{
    hpx::lcos::local::one_element_channel<int> c;

    c.set(1);
    auto p = c.set(hpx::launch::async, 2);
    c.close();
    HPX_TEST_EQ(c.get(hpx::launch::sync), 1);
    HPX_TEST(p.wait_for(std::chrono::seconds(1)) == hpx::future_status::ready);
    HPX_TEST(p.has_exception());
}

///////////////////////////////////////////////////////////////////////////////
// A continuation that runs inline (hpx::launch::sync) when a channel makes a
// future ready may use the channel again: the channel's lock is released
// before. These used to deadlock.

// one_element_channel: set makes a pending get ready
void one_element_channel_set_reenters_get()
{
    hpx::lcos::local::one_element_channel<int> c;
    hpx::future<int> next;
    hpx::future<void> f =
        c.get().then(hpx::launch::sync, [&](hpx::future<int>&& value) {
            HPX_TEST_EQ(value.get(), 1);
            next = c.get();
        });

    c.set(1);
    f.get();

    c.set(2);
    HPX_TEST_EQ(next.get(), 2);
}

// one_element_channel: get makes a pending set ready
void one_element_channel_get_reenters_set()
{
    hpx::lcos::local::one_element_channel<int> c;
    c.set(1);

    hpx::future<void> next;
    hpx::future<void> f =
        c.set(hpx::launch::async, 2)
            .then(hpx::launch::sync, [&](hpx::future<void>&& done) {
                done.get();
                next = c.set(hpx::launch::async, 3);
            });

    HPX_TEST_EQ(c.get(hpx::launch::sync), 1);
    f.get();
    HPX_TEST_EQ(c.get(hpx::launch::sync), 2);
    next.get();
    HPX_TEST_EQ(c.get(hpx::launch::sync), 3);
}

// close cancels a pending get, its continuation uses the closed channel
template <typename Channel>
void close_reenters_get()
{
    Channel c;
    bool canceled = false;
    bool closed = false;
    hpx::future<void> f =
        c.get().then(hpx::launch::sync, [&](hpx::future<int>&& value) {
            try
            {
                value.get();
            }
            catch (hpx::exception const&)
            {
                canceled = true;
            }

            // the channel is closed and empty now
            try
            {
                c.get(hpx::launch::sync);
            }
            catch (hpx::exception const&)
            {
                closed = true;
            }
        });

    c.close();
    f.get();
    HPX_TEST(canceled);
    HPX_TEST(closed);
}

///////////////////////////////////////////////////////////////////////////////
// store_received unlocks the given lock before it sets the value of the
// entry; a close (cancel_waiting) in that gap must leave the entry alone
template <typename Buffer>
struct cancel_on_unlock
{
    void unlock()
    {
        canceled = buffer.cancel_waiting(
            std::make_exception_ptr(std::runtime_error("closed")));
    }

    Buffer& buffer;
    std::size_t canceled = static_cast<std::size_t>(-1);
};

void receive_buffer_close_while_storing()
{
    {
        using buffer_type = hpx::lcos::local::receive_buffer<int>;
        buffer_type buffer;
        cancel_on_unlock<buffer_type> lock{buffer};

        buffer.store_received(0, 42, &lock);
        HPX_TEST_EQ(lock.canceled, std::size_t(0));
        HPX_TEST_EQ(buffer.receive(0).get(), 42);
        HPX_TEST(buffer.empty());
    }
    {
        using buffer_type = hpx::lcos::local::receive_buffer<void>;
        buffer_type buffer;
        cancel_on_unlock<buffer_type> lock{buffer};

        buffer.store_received(0, &lock);
        HPX_TEST_EQ(lock.canceled, std::size_t(0));
        hpx::future<void> f = buffer.receive(0);
        HPX_TEST(f.is_ready() && !f.has_exception());
        HPX_TEST(buffer.empty());
    }
}

// one_element_channel: get makes room for a pending set whose value can't be
// stored (its move assignment throws). The popped value is not lost, the set
// fails with the exception instead of staying pending, and its continuation
// may use the channel.
struct throwing_move_assignment
{
    // throw from the next move assignment
    static std::atomic<bool> armed;

    throwing_move_assignment() = default;
    explicit throwing_move_assignment(int v) noexcept
      : value(v)
    {
    }

    throwing_move_assignment(throwing_move_assignment const&) = default;
    throwing_move_assignment(throwing_move_assignment&&) = default;
    throwing_move_assignment& operator=(
        throwing_move_assignment const&) = default;

    throwing_move_assignment& operator=(throwing_move_assignment&& rhs)
    {
        if (armed.exchange(false))
        {
            throw std::runtime_error("move assignment failed");
        }
        value = rhs.value;
        return *this;
    }

    int value = 0;
};

std::atomic<bool> throwing_move_assignment::armed(false);

void one_element_channel_get_fails_pending_set()
{
    using value_type = throwing_move_assignment;

    hpx::lcos::local::one_element_channel<value_type> c;
    c.set(value_type(1));

    bool failed = false;
    hpx::future<void> next;
    hpx::future<void> f =
        c.set(hpx::launch::async, value_type(2))
            .then(hpx::launch::sync, [&](hpx::future<void>&& done) {
                try
                {
                    done.get();
                }
                catch (std::runtime_error const&)
                {
                    failed = true;
                }
                // the value of the failed set was not stored, the slot is
                // empty again
                next = c.set(hpx::launch::async, value_type(3));
            });

    value_type::armed = true;
    HPX_TEST_EQ(c.get(hpx::launch::sync).value, 1);
    HPX_TEST(!value_type::armed);

    HPX_TEST(f.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready);
    f.get();
    HPX_TEST(failed);

    HPX_TEST(
        next.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready);
    next.get();
    HPX_TEST_EQ(c.get(hpx::launch::sync).value, 3);
}

void channel_reentry()
{
    one_element_channel_set_reenters_get();
    one_element_channel_get_reenters_set();
    one_element_channel_get_fails_pending_set();
    close_reenters_get<hpx::lcos::local::one_element_channel<int>>();
    close_reenters_get<hpx::lcos::local::channel<int>>();
}

int hpx_main()
{
    calculate_sum();
    pingpong();
    pingpong1();
    pingpong_void();
    pingpong_void1();
    dispatch_work();
    channel_range();
    channel_range_void();
    channel_range_close_while_waiting<hpx::lcos::local::channel<int>>();
    channel_range_close_while_waiting<hpx::lcos::local::channel<>>();
    channel_range_close_while_waiting<
        hpx::lcos::local::one_element_channel<int>>();

    deadlock_test();
    closed_channel_get();
    closed_channel_get_generation();
    closed_channel_set();

    deadlock_test1();
    closed_channel_get1();
    closed_channel_set1();
    closed_one_element_channel_pending_get();
    closed_one_element_channel_pending_set();

    channel_reentry();
    receive_buffer_close_while_storing();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
