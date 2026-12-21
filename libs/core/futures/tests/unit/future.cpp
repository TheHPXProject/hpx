//  Copyright (C) 2012-2026 Hartmut Kaiser
//  (C) Copyright 2008-10 Anthony Williams
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See
//  accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
struct X
{
    int i;

    X()
      : i(42)
    {
    }

    X(X&& other)
      : i(other.i)
    {
        other.i = 0;
    }

    ~X() {}
};

int make_int()
{
    return 42;
}

int throw_runtime_error()
{
    throw std::runtime_error("42");
}

void set_promise_thread(hpx::promise<int>* p)
{
    p->set_value(42);
}

struct my_exception
{
};

void set_promise_exception_thread(hpx::promise<int>* p)
{
    p->set_exception(std::make_exception_ptr(my_exception()));
}

///////////////////////////////////////////////////////////////////////////////
void test_store_value_from_thread()
{
    hpx::promise<int> pi2;
    hpx::future<int> fi2(pi2.get_future());
    hpx::thread t(&set_promise_thread, &pi2);
    fi2.wait();
    HPX_TEST(fi2.is_ready());
    HPX_TEST(fi2.has_value());
    HPX_TEST(!fi2.has_exception());
    int j = fi2.get();
    HPX_TEST_EQ(j, 42);
    t.join();
}

///////////////////////////////////////////////////////////////////////////////
void test_store_exception()
{
    hpx::promise<int> pi3;
    hpx::future<int> fi3 = pi3.get_future();
    hpx::thread t(&set_promise_exception_thread, &pi3);
    fi3.wait();

    HPX_TEST(fi3.is_ready());
    HPX_TEST(!fi3.has_value());
    HPX_TEST(fi3.has_exception());
    try
    {
        fi3.get();
        HPX_TEST(false);
    }
    catch (my_exception)
    {
        HPX_TEST(true);
    }
    t.join();
}

///////////////////////////////////////////////////////////////////////////////
void test_initial_state()
{
    hpx::future<int> fi;
    HPX_TEST(!fi.is_ready());
    HPX_TEST(!fi.has_value());
    HPX_TEST(!fi.has_exception());
    try
    {
        fi.get();
        HPX_TEST(false);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::no_state);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_waiting_future()
{
    hpx::promise<int> pi;
    hpx::future<int> fi;
    fi = pi.get_future();

    HPX_TEST(!fi.is_ready());
    HPX_TEST(!fi.has_value());
    HPX_TEST(!fi.has_exception());

    // fulfill the promise so the destructor of promise is happy.
    pi.set_value(0);
}

///////////////////////////////////////////////////////////////////////////////
void test_cannot_get_future_twice()
{
    hpx::promise<int> pi;
    pi.get_future();

    try
    {
        pi.get_future();
        HPX_TEST(false);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::future_already_retrieved);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_set_value_updates_future_status()
{
    hpx::promise<int> pi;
    hpx::future<int> fi;
    fi = pi.get_future();

    pi.set_value(42);

    HPX_TEST(fi.is_ready());
    HPX_TEST(fi.has_value());
    HPX_TEST(!fi.has_exception());
}

///////////////////////////////////////////////////////////////////////////////
void test_set_value_can_be_retrieved()
{
    hpx::promise<int> pi;
    hpx::future<int> fi;
    fi = pi.get_future();

    pi.set_value(42);

    fi.wait();
    HPX_TEST(fi.is_ready());
    HPX_TEST(fi.has_value());
    HPX_TEST(!fi.has_exception());
    int i = fi.get();
    HPX_TEST_EQ(i, 42);
}

///////////////////////////////////////////////////////////////////////////////
void test_set_value_can_be_moved()
{
    hpx::promise<int> pi;
    hpx::future<int> fi;
    fi = pi.get_future();

    pi.set_value(42);

    fi.wait();
    HPX_TEST(fi.is_ready());
    HPX_TEST(fi.has_value());
    HPX_TEST(!fi.has_exception());
    int i = 0;
    HPX_TEST(i = fi.get());
    HPX_TEST_EQ(i, 42);
}

///////////////////////////////////////////////////////////////////////////////
void test_future_from_packaged_task_is_waiting()
{
    hpx::packaged_task<int()> pt(make_int);
    hpx::future<int> fi = pt.get_future();

    HPX_TEST(!fi.is_ready());
    HPX_TEST(!fi.has_value());
    HPX_TEST(!fi.has_exception());
}

///////////////////////////////////////////////////////////////////////////////
void test_invoking_a_packaged_task_populates_future()
{
    hpx::packaged_task<int()> pt(make_int);
    hpx::future<int> fi = pt.get_future();

    pt();

    HPX_TEST(fi.is_ready());
    HPX_TEST(fi.has_value());
    HPX_TEST(!fi.has_exception());

    int i = fi.get();
    HPX_TEST_EQ(i, 42);
}

///////////////////////////////////////////////////////////////////////////////
void test_invoking_a_packaged_task_twice_throws()
{
    hpx::packaged_task<int()> pt(make_int);

    pt();
    try
    {
        pt();
        HPX_TEST(false);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::promise_already_satisfied);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
    // retrieve the future so the destructor of packaged_task is happy.
    // Otherwise, an exception will be tried to set to future_data which
    // leads to another exception to the fact that the future has already been
    // set.
    pt.get_future().get();
}

///////////////////////////////////////////////////////////////////////////////
void test_invoking_a_packaged_task_twice_does_not_rerun_callable()
{
    // a callable that returns normally
    {
        int calls = 0;
        hpx::packaged_task<int()> pt([&calls]() { return ++calls; });
        hpx::future<int> f = pt.get_future();

        pt();
        HPX_TEST_EQ(calls, 1);

        try
        {
            pt();
            HPX_TEST(false);
        }
        catch (hpx::exception const& e)
        {
            HPX_TEST_EQ(e.get_error(), hpx::error::promise_already_satisfied);
        }
        catch (...)
        {
            HPX_TEST(false);
        }

        // the rejected second call must not have run the callable again
        HPX_TEST_EQ(calls, 1);
        HPX_TEST_EQ(f.get(), 1);
    }

    // a callable that throws: its exception is the stored result, so the
    // second call must not run it again either
    {
        int calls = 0;
        hpx::packaged_task<int()> pt([&calls]() -> int {
            ++calls;
            throw std::runtime_error("first call");
        });
        hpx::future<int> f = pt.get_future();

        pt();
        HPX_TEST_EQ(calls, 1);

        try
        {
            pt();
            HPX_TEST(false);
        }
        catch (hpx::exception const& e)
        {
            HPX_TEST_EQ(e.get_error(), hpx::error::promise_already_satisfied);
        }
        catch (...)
        {
            HPX_TEST(false);
        }

        HPX_TEST_EQ(calls, 1);
        HPX_TEST_THROW(f.get(), std::runtime_error);
    }

    // reset() installs a fresh shared state, so the task may run again
    {
        int calls = 0;
        hpx::packaged_task<int()> pt([&calls]() { return ++calls; });
        hpx::future<int> f1 = pt.get_future();

        pt();
        HPX_TEST_EQ(f1.get(), 1);

        pt.reset();
        hpx::future<int> f2 = pt.get_future();
        pt();

        HPX_TEST_EQ(calls, 2);
        HPX_TEST_EQ(f2.get(), 2);
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_cannot_get_future_twice_from_task()
{
    hpx::packaged_task<int()> pt(make_int);
    pt.get_future();
    try
    {
        pt.get_future();
        HPX_TEST(false);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::future_already_retrieved);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
}

void test_task_stores_exception_if_function_throws()
{
    hpx::packaged_task<int()> pt(throw_runtime_error);
    hpx::future<int> fi = pt.get_future();

    pt();

    HPX_TEST(fi.is_ready());
    HPX_TEST(!fi.has_value());
    HPX_TEST(fi.has_exception());
    try
    {
        fi.get();
        HPX_TEST(false);
    }
    catch (std::exception&)
    {
        HPX_TEST(true);
    }
    catch (...)
    {
        HPX_TEST(!"Unknown exception thrown");
    }
}

void test_void_promise()
{
    hpx::promise<void> p;
    hpx::future<void> f = p.get_future();

    p.set_value();
    HPX_TEST(f.is_ready());
    HPX_TEST(f.has_value());
    HPX_TEST(!f.has_exception());
}

void test_reference_promise()
{
    hpx::promise<int&> p;
    hpx::future<int&> f = p.get_future();
    int i = 42;
    p.set_value(i);
    HPX_TEST(f.is_ready());
    HPX_TEST(f.has_value());
    HPX_TEST(!f.has_exception());
    HPX_TEST_EQ(&f.get(), &i);
}

void do_nothing() {}

void test_task_returning_void()
{
    hpx::packaged_task<void()> pt(do_nothing);
    hpx::future<void> fi = pt.get_future();

    pt();

    HPX_TEST(fi.is_ready());
    HPX_TEST(fi.has_value());
    HPX_TEST(!fi.has_exception());
}

int global_ref_target = 0;

int& return_ref()
{
    return global_ref_target;
}

void test_task_returning_reference()
{
    hpx::packaged_task<int&()> pt(return_ref);
    hpx::future<int&> fi = pt.get_future();

    pt();

    HPX_TEST(fi.is_ready());
    HPX_TEST(fi.has_value());
    HPX_TEST(!fi.has_exception());
    int& i = fi.get();
    HPX_TEST_EQ(&i, &global_ref_target);
}

void test_future_for_move_only_udt()
{
    hpx::promise<X> pt;
    hpx::future<X> fi = pt.get_future();

    pt.set_value(X());
    X res(fi.get());
    HPX_TEST_EQ(res.i, 42);
}

void test_future_for_string()
{
    hpx::promise<std::string> pt;
    hpx::future<std::string> fi1 = pt.get_future();

    pt.set_value(std::string("hello"));
    std::string res(fi1.get());
    HPX_TEST_EQ(res, "hello");

    hpx::promise<std::string> pt2;
    fi1 = pt2.get_future();

    std::string const s = "goodbye";

    pt2.set_value(s);
    res = fi1.get();
    HPX_TEST_EQ(res, "goodbye");

    hpx::promise<std::string> pt3;
    fi1 = pt3.get_future();

    std::string s2 = "foo";

    pt3.set_value(s2);
    res = fi1.get();
    HPX_TEST_EQ(res, "foo");
}

hpx::spinlock callback_mutex;
unsigned callback_called = 0;

void wait_callback(hpx::future<int>)
{
    std::lock_guard<hpx::spinlock> lk(callback_mutex);
    ++callback_called;
}

void promise_set_value(hpx::promise<int>& pi)
{
    try
    {
        pi.set_value(42);
    }
    // NOLINTNEXTLINE(bugprone-empty-catch)
    catch (...)
    {
    }
}

void test_wait_callback()
{
    callback_called = 0;
    hpx::promise<int> pi;
    hpx::future<int> fi = pi.get_future();

    hpx::future<void> ft = fi.then(&wait_callback);
    hpx::thread t(&promise_set_value, std::ref(pi));

    ft.wait();

    t.join();

    HPX_TEST_EQ(callback_called, 1U);
    ft.wait();
    ft.wait();
    ft.get();
    HPX_TEST_EQ(callback_called, 1U);
}

void do_nothing_callback(hpx::promise<int>& /*pi*/)
{
    std::lock_guard<hpx::spinlock> lk(callback_mutex);
    ++callback_called;
}

void test_wait_callback_with_timed_wait()
{
    callback_called = 0;
    hpx::promise<int> pi;
    hpx::future<int> fi = pi.get_future();

    hpx::future<void> fv =
        fi.then(hpx::bind(&do_nothing_callback, std::ref(pi)));

    int state = static_cast<int>(fv.wait_for(std::chrono::milliseconds(100)));
    HPX_TEST_EQ(state, static_cast<int>(hpx::future_status::timeout));
    HPX_TEST_EQ(callback_called, 0U);

    state = static_cast<int>(fv.wait_for(std::chrono::milliseconds(100)));
    HPX_TEST_EQ(state, static_cast<int>(hpx::future_status::timeout));
    state = static_cast<int>(fv.wait_for(std::chrono::milliseconds(100)));
    HPX_TEST_EQ(state, static_cast<int>(hpx::future_status::timeout));
    HPX_TEST_EQ(callback_called, 0U);

    pi.set_value(42);

    state = static_cast<int>(fv.wait_for(std::chrono::milliseconds(100)));
    HPX_TEST_EQ(state, static_cast<int>(hpx::future_status::ready));

    HPX_TEST_EQ(callback_called, 1U);
}

///////////////////////////////////////////////////////////////////////////////
void test_wait_for_returns_as_soon_as_value_is_set()
{
    hpx::promise<int> p;
    hpx::future<int> f = p.get_future();

    hpx::thread t([&p]() {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
        p.set_value(42);
    });

    std::chrono::steady_clock::time_point const start =
        std::chrono::steady_clock::now();
    hpx::future_status const status = f.wait_for(std::chrono::seconds(2));
    std::chrono::steady_clock::time_point const end =
        std::chrono::steady_clock::now();

    HPX_TEST_EQ(
        static_cast<int>(status), static_cast<int>(hpx::future_status::ready));
    HPX_TEST(end - start < std::chrono::milliseconds(1500));
    HPX_TEST_EQ(f.get(), 42);

    t.join();
}

void test_wait_until_returns_as_soon_as_value_is_set()
{
    hpx::promise<int> p;
    hpx::future<int> f = p.get_future();

    hpx::thread t([&p]() {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
        p.set_value(42);
    });

    std::chrono::steady_clock::time_point const start =
        std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point const abs_time =
        start + std::chrono::seconds(2);
    hpx::future_status const status = f.wait_until(abs_time);
    std::chrono::steady_clock::time_point const end =
        std::chrono::steady_clock::now();

    HPX_TEST_EQ(
        static_cast<int>(status), static_cast<int>(hpx::future_status::ready));
    HPX_TEST(end - start < std::chrono::milliseconds(1500));
    HPX_TEST_EQ(f.get(), 42);

    t.join();
}

void test_wait_for_returns_as_soon_as_exception_is_set()
{
    hpx::promise<int> p;
    hpx::future<int> f = p.get_future();

    hpx::thread t([&p]() {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
        p.set_exception(std::make_exception_ptr(my_exception()));
    });

    std::chrono::steady_clock::time_point const start =
        std::chrono::steady_clock::now();
    hpx::future_status const status = f.wait_for(std::chrono::seconds(10));
    std::chrono::steady_clock::time_point const end =
        std::chrono::steady_clock::now();

    HPX_TEST_EQ(
        static_cast<int>(status), static_cast<int>(hpx::future_status::ready));
    HPX_TEST(end - start < std::chrono::seconds(5));

    try
    {
        f.get();
        HPX_TEST(false);
    }
    catch (my_exception)
    {
        HPX_TEST(true);
    }

    t.join();
}

void test_wait_for_times_out_when_never_set()
{
    hpx::promise<int> p;
    hpx::future<int> const f = p.get_future();

    std::chrono::steady_clock::time_point const start =
        std::chrono::steady_clock::now();
    hpx::future_status const status =
        f.wait_for(std::chrono::milliseconds(200));
    std::chrono::steady_clock::time_point const end =
        std::chrono::steady_clock::now();

    HPX_TEST_EQ(static_cast<int>(status),
        static_cast<int>(hpx::future_status::timeout));
    HPX_TEST(end - start >= std::chrono::milliseconds(150));

    // fulfill the promise so the destructor of promise is happy.
    p.set_value(0);
}

void test_packaged_task_can_be_moved()
{
    hpx::packaged_task<int()> pt(make_int);
    hpx::future<int> const fi = pt.get_future();
    HPX_TEST(!fi.is_ready());

    hpx::packaged_task<int()> pt2(std::move(pt));
    HPX_TEST(!fi.is_ready());

    try
    {
        pt();    // NOLINT
        HPX_TEST(!"Can invoke moved task!");
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::no_state);
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(!fi.is_ready());

    pt2();

    HPX_TEST(fi.is_ready());
}

void test_destroying_a_promise_stores_broken_promise()
{
    hpx::future<int> f;

    {
        hpx::promise<int> p;
        f = p.get_future();
    }

    HPX_TEST(f.is_ready());
    HPX_TEST(f.has_exception());
    try
    {
        f.get();
        HPX_TEST(false);    // shouldn't get here
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::broken_promise);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
}

void test_destroying_a_packaged_task_stores_broken_task()
{
    hpx::future<int> f;

    {
        hpx::packaged_task<int()> p(make_int);
        f = p.get_future();
    }

    HPX_TEST(f.is_ready());
    HPX_TEST(f.has_exception());
    try
    {
        f.get();
        HPX_TEST(false);    // shouldn't get here
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::broken_promise);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
}

void test_assign_to_void()
{
    hpx::future<void> f1 = hpx::make_ready_future(42);
    f1.get();

    hpx::shared_future<void> f2 = hpx::make_ready_future(42).share();
    f2.get();
}

///////////////////////////////////////////////////////////////////////////////
// set_value placement-news the result before publishing the shared state, so
// a second setter still observes an empty state and can construct over the
// object the first setter is still constructing.
struct overlap_value
{
    int id;

    explicit overlap_value(int id)
      : id(id)
    {
    }

    overlap_value(overlap_value&& other) noexcept
      : id(other.id)
    {
        other.id = 0;

        int const depth = in_move.fetch_add(1, std::memory_order_relaxed) + 1;
        int seen = max_in_move.load(std::memory_order_relaxed);
        while (seen < depth &&
            !max_in_move.compare_exchange_weak(
                seen, depth, std::memory_order_relaxed))
        {
        }

        if (id == 1)
        {
            while (!release_first.load(std::memory_order_acquire))
            {
                std::this_thread::yield();
            }
        }

        in_move.fetch_sub(1, std::memory_order_relaxed);
    }

    overlap_value(overlap_value const&) = delete;
    overlap_value& operator=(overlap_value const&) = delete;
    overlap_value& operator=(overlap_value&&) = delete;

    static std::atomic<int> in_move;
    static std::atomic<int> max_in_move;
    static std::atomic<bool> release_first;
};

std::atomic<int> overlap_value::in_move{0};
std::atomic<int> overlap_value::max_in_move{0};
std::atomic<bool> overlap_value::release_first{false};

void test_concurrent_set_value_does_not_overlap_construction()
{
    overlap_value::in_move.store(0, std::memory_order_relaxed);
    overlap_value::max_in_move.store(0, std::memory_order_relaxed);
    overlap_value::release_first.store(false, std::memory_order_relaxed);

    hpx::promise<overlap_value> p;
    hpx::future<overlap_value> f = p.get_future();

    std::atomic<int> successes{0};
    std::atomic<int> already_satisfied{0};
    std::atomic<int> unexpected{0};
    std::atomic<bool> second_reached_set{false};

    std::thread first([&] {
        try
        {
            p.set_value(overlap_value(1));
            successes.fetch_add(1, std::memory_order_relaxed);
        }
        catch (hpx::exception const& e)
        {
            if (e.get_error() == hpx::error::promise_already_satisfied)
            {
                already_satisfied.fetch_add(1, std::memory_order_relaxed);
            }
            else
            {
                unexpected.fetch_add(1, std::memory_order_relaxed);
            }
        }
        catch (...)
        {
            unexpected.fetch_add(1, std::memory_order_relaxed);
        }
    });

    auto const give_up =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (overlap_value::in_move.load(std::memory_order_acquire) == 0 &&
        std::chrono::steady_clock::now() < give_up)
    {
        std::this_thread::yield();
    }

    std::thread second([&] {
        second_reached_set.store(true, std::memory_order_release);
        try
        {
            p.set_value(overlap_value(2));
            successes.fetch_add(1, std::memory_order_relaxed);
        }
        catch (hpx::exception const& e)
        {
            if (e.get_error() == hpx::error::promise_already_satisfied)
            {
                already_satisfied.fetch_add(1, std::memory_order_relaxed);
            }
            else
            {
                unexpected.fetch_add(1, std::memory_order_relaxed);
            }
        }
        catch (...)
        {
            unexpected.fetch_add(1, std::memory_order_relaxed);
        }
    });

    while (!second_reached_set.load(std::memory_order_acquire) &&
        std::chrono::steady_clock::now() < give_up)
    {
        std::this_thread::yield();
    }

    auto const overlap_deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (overlap_value::max_in_move.load(std::memory_order_relaxed) < 2 &&
        std::chrono::steady_clock::now() < overlap_deadline)
    {
        std::this_thread::yield();
    }

    overlap_value::release_first.store(true, std::memory_order_release);
    first.join();
    second.join();

    // The losing setter must be rejected without ever entering the
    // constructor that runs inside set_value. One of the two values is
    // stored.
    HPX_TEST_EQ(overlap_value::max_in_move.load(), 1);
    HPX_TEST_EQ(successes.load(), 1);
    HPX_TEST_EQ(already_satisfied.load(), 1);
    HPX_TEST_EQ(unexpected.load(), 0);

    overlap_value result = f.get();
    HPX_TEST(result.id == 1 || result.id == 2);
}

// A throwing constructor leaves the promise unset, so a later set_value
// has to be able to store a value.
struct throw_on_first_move
{
    int id;

    explicit throw_on_first_move(int id)
      : id(id)
    {
    }

    throw_on_first_move(throw_on_first_move&& other)
      : id(other.id)
    {
        other.id = 0;
        if (moves.fetch_add(1, std::memory_order_relaxed) == 0)
        {
            throw std::runtime_error("first move");
        }
    }

    throw_on_first_move(throw_on_first_move const&) = delete;
    throw_on_first_move& operator=(throw_on_first_move const&) = delete;
    throw_on_first_move& operator=(throw_on_first_move&&) = delete;

    static std::atomic<int> moves;
};

std::atomic<int> throw_on_first_move::moves{0};

void test_set_value_retries_after_constructor_throws()
{
    throw_on_first_move::moves.store(0, std::memory_order_relaxed);

    hpx::promise<throw_on_first_move> p;
    hpx::future<throw_on_first_move> f = p.get_future();

    bool threw = false;
    try
    {
        p.set_value(throw_on_first_move(1));
    }
    catch (std::runtime_error const&)
    {
        threw = true;
    }
    HPX_TEST(threw);
    HPX_TEST(!f.is_ready());

    p.set_value(throw_on_first_move(2));
    HPX_TEST_EQ(f.get().id, 2);
}

// A setter that finds another setter constructing the value has to wait for
// it: if that constructor throws, the shared state is empty again and the
// waiting setter has to store its value instead of reporting
// promise_already_satisfied.
struct throw_after_handshake
{
    int id;

    explicit throw_after_handshake(int id)
      : id(id)
    {
    }

    throw_after_handshake(throw_after_handshake&& other)
      : id(other.id)
    {
        other.id = 0;
        if (id == 1)
        {
            first_constructing.store(true, std::memory_order_release);
            while (!second_started.load(std::memory_order_acquire))
            {
                std::this_thread::yield();
            }

            // give the second setter time to reach the claim while this
            // setter still holds the shared state in 'constructing'
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            throw std::runtime_error("first setter fails");
        }
    }

    throw_after_handshake(throw_after_handshake const&) = delete;
    throw_after_handshake& operator=(throw_after_handshake const&) = delete;
    throw_after_handshake& operator=(throw_after_handshake&&) = delete;

    static std::atomic<bool> first_constructing;
    static std::atomic<bool> second_started;
};

std::atomic<bool> throw_after_handshake::first_constructing{false};
std::atomic<bool> throw_after_handshake::second_started{false};

void test_set_value_waits_for_throwing_constructor()
{
    throw_after_handshake::first_constructing.store(
        false, std::memory_order_relaxed);
    throw_after_handshake::second_started.store(
        false, std::memory_order_relaxed);

    hpx::promise<throw_after_handshake> p;
    hpx::future<throw_after_handshake> f = p.get_future();

    std::atomic<bool> first_threw{false};
    std::atomic<bool> second_stored{false};
    std::atomic<int> unexpected{0};

    std::thread first([&] {
        try
        {
            p.set_value(throw_after_handshake(1));
            unexpected.fetch_add(1, std::memory_order_relaxed);
        }
        catch (std::runtime_error const&)
        {
            first_threw.store(true, std::memory_order_relaxed);
        }
        catch (...)
        {
            unexpected.fetch_add(1, std::memory_order_relaxed);
        }
    });

    while (!throw_after_handshake::first_constructing.load(
        std::memory_order_acquire))
    {
        std::this_thread::yield();
    }

    std::thread second([&] {
        throw_after_handshake::second_started.store(
            true, std::memory_order_release);
        try
        {
            p.set_value(throw_after_handshake(2));
            second_stored.store(true, std::memory_order_relaxed);
        }
        catch (...)
        {
            unexpected.fetch_add(1, std::memory_order_relaxed);
        }
    });

    first.join();
    second.join();

    HPX_TEST(first_threw.load());
    HPX_TEST(second_stored.load());
    HPX_TEST_EQ(unexpected.load(), 0);

    // don't block on a shared state that was never set
    HPX_TEST(f.is_ready());
    if (f.is_ready())
    {
        HPX_TEST_EQ(f.get().id, 2);
    }
}

// The constructor run by set_value may attach a continuation to the shared
// state that is being set. This must not deadlock on the shared state's lock.
struct then_in_move
{
    int id;

    explicit then_in_move(int id)
      : id(id)
    {
    }

    then_in_move(then_in_move&& other) noexcept
      : id(other.id)
    {
        other.id = 0;
        if (hpx::shared_future<then_in_move>* sf = attach_to.exchange(nullptr))
        {
            continuation = sf->then([](hpx::shared_future<then_in_move>&& f) {
                return f.get().id;
            });
        }
    }

    then_in_move(then_in_move const&) = delete;
    then_in_move& operator=(then_in_move const&) = delete;
    then_in_move& operator=(then_in_move&&) = delete;

    static std::atomic<hpx::shared_future<then_in_move>*> attach_to;
    static hpx::future<int> continuation;
};

std::atomic<hpx::shared_future<then_in_move>*> then_in_move::attach_to{nullptr};
hpx::future<int> then_in_move::continuation;

void test_set_value_constructor_attaches_continuation()
{
    hpx::promise<then_in_move> p;
    hpx::shared_future<then_in_move> sf = p.get_future().share();

    then_in_move::attach_to.store(&sf);
    p.set_value(then_in_move(42));

    HPX_TEST(then_in_move::attach_to.load() == nullptr);
    HPX_TEST(then_in_move::continuation.valid());
    HPX_TEST_EQ(then_in_move::continuation.get(), 42);
    HPX_TEST_EQ(sf.get().id, 42);
}

///////////////////////////////////////////////////////////////////////////////
using hpx::program_options::options_description;
using hpx::program_options::variables_map;

int hpx_main(variables_map&)
{
    {
        test_store_value_from_thread();
        test_store_exception();
        test_initial_state();
        test_waiting_future();
        test_cannot_get_future_twice();
        test_set_value_updates_future_status();
        test_set_value_can_be_retrieved();
        test_set_value_can_be_moved();
        test_future_from_packaged_task_is_waiting();
        test_invoking_a_packaged_task_populates_future();
        test_invoking_a_packaged_task_twice_throws();
        test_invoking_a_packaged_task_twice_does_not_rerun_callable();
        {
            hpx::packaged_task<int()> task([] { return 42; });
            hpx::error_code ec;
            auto first = task.get_future(ec);
            HPX_TEST(!ec);
            try
            {
                auto second = task.get_future(ec);
                HPX_TEST(!second.valid());
                HPX_TEST_EQ(ec.value(),
                    static_cast<int>(hpx::error::future_already_retrieved));
            }
            catch (hpx::exception const&)
            {
                HPX_TEST(false);
            }
            task();
            HPX_TEST_EQ(first.get(), 42);
        }
        test_cannot_get_future_twice_from_task();
        test_task_stores_exception_if_function_throws();
        test_void_promise();
        test_reference_promise();
        test_task_returning_void();
        test_task_returning_reference();
        test_future_for_move_only_udt();
        test_future_for_string();
        test_wait_callback();
        test_wait_callback_with_timed_wait();
        test_wait_for_returns_as_soon_as_value_is_set();
        test_wait_until_returns_as_soon_as_value_is_set();
        test_wait_for_returns_as_soon_as_exception_is_set();
        test_wait_for_times_out_when_never_set();
        test_packaged_task_can_be_moved();
        test_destroying_a_promise_stores_broken_promise();
        test_destroying_a_packaged_task_stores_broken_task();
        test_assign_to_void();
        test_concurrent_set_value_does_not_overlap_construction();
        test_set_value_retries_after_constructor_throws();
        test_set_value_waits_for_throwing_constructor();
        test_set_value_constructor_attaches_continuation();
    }

    hpx::local::finalize();
    return hpx::util::report_errors();
}

///////////////////////////////////////////////////////////////////////////////
int main(int argc, char* argv[])
{
    // Configure application-specific options
    options_description cmdline("Usage: " HPX_APPLICATION_STRING " [options]");

    // We force this test to use several threads by default.
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = cmdline;
    init_args.cfg = cfg;

    return hpx::local::init(hpx_main, argc, argv, init_args);
}
