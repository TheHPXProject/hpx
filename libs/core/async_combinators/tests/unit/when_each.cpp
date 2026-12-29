//  Copyright (c) 2016 Lukas Troska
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
#include <cstddef>
#include <deque>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
template <unsigned id>
unsigned make_unsigned_slowly()
{
    hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    return id;
}

template <class Container>
void test_when_each_from_list()
{
    unsigned count = 10;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    Container futures1;
    Container futures2;

    for (unsigned j = 0; j < count; ++j)
    {
        futures1.push_back(
            hpx::make_ready_future_after(std::chrono::milliseconds(100), j));

        futures2.push_back(
            hpx::make_ready_future_after(std::chrono::milliseconds(100), j));
    }

    hpx::future<void> r = hpx::when_each(callback, futures1);

    hpx::future<void> rwi = hpx::when_each(callback_with_index, futures2);

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    for (auto const& f : futures1)
        HPX_TEST(!f.valid());

    for (auto const& f : futures2)
        HPX_TEST(!f.valid());
}

template <class Container>
void test_when_each_from_list_iterators()
{
    unsigned count = 10;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    Container futures1;
    Container futures2;

    for (unsigned j = 0; j < count; ++j)
    {
        futures1.push_back(
            hpx::make_ready_future_after(std::chrono::milliseconds(100), j));

        futures2.push_back(
            hpx::make_ready_future_after(std::chrono::milliseconds(100), j));
    }

    hpx::future<void> r =
        hpx::when_each(callback, futures1.begin(), futures1.end());

    hpx::future<void> rwi =
        hpx::when_each(callback_with_index, futures2.begin(), futures2.end());

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    for (auto const& f : futures1)
        HPX_TEST(!f.valid());

    for (auto const& f : futures2)
        HPX_TEST(!f.valid());
}

template <class Container>
void test_when_each_n_from_list_iterators()
{
    unsigned count = 10;
    unsigned n = 5;

    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback_n = [n, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, n);
    };

    auto callback_with_index_n = [n, &call_with_index_count](std::size_t idx,
                                     hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, n);
    };

    Container futures1;
    Container futures2;

    for (unsigned j = 0; j < count; ++j)
    {
        futures1.push_back(
            hpx::make_ready_future_after(std::chrono::milliseconds(100), j));

        futures2.push_back(
            hpx::make_ready_future_after(std::chrono::milliseconds(100), j));
    }

    hpx::future<void> r = hpx::when_each_n(callback_n, futures1.begin(), n);

    hpx::future<void> rwi =
        hpx::when_each_n(callback_with_index_n, futures2.begin(), n);

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, n);
    HPX_TEST_EQ(call_with_index_count, n);

    unsigned num = 0;
    for (auto it = futures1.begin(); num < n; ++num, ++it)
    {
        HPX_TEST(!it->valid());
    }

    num = 0;
    for (auto it = futures2.begin(); num < n; ++num, ++it)
    {
        HPX_TEST(!it->valid());
    }
}

void test_when_each_one_future()
{
    unsigned count = 1;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    hpx::future<unsigned> f = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> g = hpx::make_ready_future(static_cast<unsigned>(0));

    hpx::future<void> r = hpx::when_each(callback, std::move(f));
    hpx::future<void> rwi = hpx::when_each(callback_with_index, std::move(g));

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    HPX_TEST(!f.valid());    // NOLINT
    HPX_TEST(!g.valid());    // NOLINT
}

void test_when_each_two_futures()
{
    unsigned count = 2;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    hpx::future<unsigned> f1 = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> f2 = hpx::make_ready_future(static_cast<unsigned>(1));
    hpx::future<unsigned> g1 = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> g2 = hpx::make_ready_future(static_cast<unsigned>(1));

    hpx::future<void> r =
        hpx::when_each(callback, std::move(f1), std::move(f2));

    hpx::future<void> rwi =
        hpx::when_each(callback_with_index, std::move(g1), std::move(g2));

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    HPX_TEST(!f1.valid());    // NOLINT
    HPX_TEST(!f2.valid());    // NOLINT
    HPX_TEST(!g1.valid());    // NOLINT
    HPX_TEST(!g2.valid());    // NOLINT
}

void test_when_each_three_futures()
{
    unsigned count = 3;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    hpx::future<unsigned> f1 = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> f2 = hpx::make_ready_future(static_cast<unsigned>(1));
    hpx::future<unsigned> f3 = hpx::make_ready_future(static_cast<unsigned>(2));
    hpx::future<unsigned> g1 = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> g2 = hpx::make_ready_future(static_cast<unsigned>(1));
    hpx::future<unsigned> g3 = hpx::make_ready_future(static_cast<unsigned>(2));

    hpx::future<void> r =
        hpx::when_each(callback, std::move(f1), std::move(f2), std::move(f3));

    hpx::future<void> rwi = hpx::when_each(
        callback_with_index, std::move(g1), std::move(g2), std::move(g3));

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    HPX_TEST(!f1.valid());    // NOLINT
    HPX_TEST(!f2.valid());    // NOLINT
    HPX_TEST(!f3.valid());    // NOLINT
    HPX_TEST(!g1.valid());    // NOLINT
    HPX_TEST(!g2.valid());    // NOLINT
    HPX_TEST(!g3.valid());    // NOLINT
}

void test_when_each_four_futures()
{
    unsigned count = 4;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    hpx::future<unsigned> f1 = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> f2 = hpx::make_ready_future(static_cast<unsigned>(1));
    hpx::future<unsigned> f3 = hpx::make_ready_future(static_cast<unsigned>(2));
    hpx::future<unsigned> f4 = hpx::make_ready_future(static_cast<unsigned>(3));
    hpx::future<unsigned> g1 = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> g2 = hpx::make_ready_future(static_cast<unsigned>(1));
    hpx::future<unsigned> g3 = hpx::make_ready_future(static_cast<unsigned>(2));
    hpx::future<unsigned> g4 = hpx::make_ready_future(static_cast<unsigned>(3));

    hpx::future<void> r = hpx::when_each(
        callback, std::move(f1), std::move(f2), std::move(f3), std::move(f4));

    hpx::future<void> rwi = hpx::when_each(callback_with_index, std::move(g1),
        std::move(g2), std::move(g3), std::move(g4));

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    HPX_TEST(!f1.valid());    // NOLINT
    HPX_TEST(!f2.valid());    // NOLINT
    HPX_TEST(!f3.valid());    // NOLINT
    HPX_TEST(!f4.valid());    // NOLINT
    HPX_TEST(!g1.valid());    // NOLINT
    HPX_TEST(!g2.valid());    // NOLINT
    HPX_TEST(!g3.valid());    // NOLINT
    HPX_TEST(!g4.valid());    // NOLINT
}

void test_when_each_five_futures()
{
    unsigned count = 5;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    hpx::future<unsigned> f1 = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> f2 = hpx::make_ready_future(static_cast<unsigned>(1));
    hpx::future<unsigned> f3 = hpx::make_ready_future(static_cast<unsigned>(2));
    hpx::future<unsigned> f4 = hpx::make_ready_future(static_cast<unsigned>(3));
    hpx::future<unsigned> f5 = hpx::make_ready_future(static_cast<unsigned>(4));
    hpx::future<unsigned> g1 = hpx::make_ready_future(static_cast<unsigned>(0));
    hpx::future<unsigned> g2 = hpx::make_ready_future(static_cast<unsigned>(1));
    hpx::future<unsigned> g3 = hpx::make_ready_future(static_cast<unsigned>(2));
    hpx::future<unsigned> g4 = hpx::make_ready_future(static_cast<unsigned>(3));
    hpx::future<unsigned> g5 = hpx::make_ready_future(static_cast<unsigned>(4));

    hpx::future<void> r = hpx::when_each(callback, std::move(f1), std::move(f2),
        std::move(f3), std::move(f4), std::move(f5));

    hpx::future<void> rwi = hpx::when_each(callback_with_index, std::move(g1),
        std::move(g2), std::move(g3), std::move(g4), std::move(g5));

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    HPX_TEST(!f1.valid());    // NOLINT
    HPX_TEST(!f2.valid());    // NOLINT
    HPX_TEST(!f3.valid());    // NOLINT
    HPX_TEST(!f4.valid());    // NOLINT
    HPX_TEST(!f5.valid());    // NOLINT
    HPX_TEST(!g1.valid());    // NOLINT
    HPX_TEST(!g2.valid());    // NOLINT
    HPX_TEST(!g3.valid());    // NOLINT
    HPX_TEST(!g4.valid());    // NOLINT
    HPX_TEST(!g5.valid());    // NOLINT
}

void test_when_each_late_future()
{
    unsigned count = 2;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    hpx::lcos::local::futures_factory<unsigned()> pt0(make_unsigned_slowly<0>);
    hpx::lcos::local::futures_factory<unsigned()> pt1(make_unsigned_slowly<1>);
    hpx::lcos::local::futures_factory<unsigned()> pt2(make_unsigned_slowly<0>);
    hpx::lcos::local::futures_factory<unsigned()> pt3(make_unsigned_slowly<1>);

    hpx::future<unsigned> f1 = pt0.get_future();
    pt0.post();
    hpx::future<unsigned> f2 = pt1.get_future();

    hpx::future<void> r =
        hpx::when_each(callback, std::move(f1), std::move(f2));

    pt1.post();

    r.get();

    HPX_TEST(!f1.valid());    // NOLINT
    HPX_TEST(!f2.valid());    // NOLINT

    hpx::future<unsigned> g1 = pt2.get_future();
    pt2.post();
    hpx::future<unsigned> g2 = pt3.get_future();

    hpx::future<void> rwi =
        hpx::when_each(callback_with_index, std::move(g1), std::move(g2));

    pt3.post();

    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    HPX_TEST(!g1.valid());    // NOLINT
    HPX_TEST(!g2.valid());    // NOLINT
}

void test_when_each_deferred_futures()
{
    unsigned count = 2;
    unsigned call_count = 0;
    unsigned call_with_index_count = 0;

    auto callback = [count, &call_count](hpx::future<unsigned> fut) {
        ++call_count;

        unsigned id = fut.get();

        HPX_TEST_LT(id, count);
    };

    auto callback_with_index = [count, &call_with_index_count](
                                   std::size_t idx, hpx::future<unsigned> fut) {
        ++call_with_index_count;

        unsigned id = fut.get();

        HPX_TEST_EQ(idx, id);
        HPX_TEST_LT(id, count);
    };

    hpx::future<unsigned> f1 =
        hpx::async(hpx::launch::deferred, &make_unsigned_slowly<0>);
    hpx::future<unsigned> f2 =
        hpx::async(hpx::launch::deferred, &make_unsigned_slowly<1>);

    hpx::future<unsigned> g1 =
        hpx::async(hpx::launch::deferred, &make_unsigned_slowly<0>);
    hpx::future<unsigned> g2 =
        hpx::async(hpx::launch::deferred, &make_unsigned_slowly<1>);

    hpx::future<void> r =
        hpx::when_each(callback, std::move(f1), std::move(f2));

    hpx::future<void> rwi =
        hpx::when_each(callback_with_index, std::move(g1), std::move(g2));

    r.get();
    rwi.get();

    HPX_TEST_EQ(call_count, count);
    HPX_TEST_EQ(call_with_index_count, count);

    HPX_TEST(!f1.valid());    // NOLINT
    HPX_TEST(!f2.valid());    // NOLINT

    HPX_TEST(!g1.valid());    // NOLINT
    HPX_TEST(!g2.valid());    // NOLINT
}

///////////////////////////////////////////////////////////////////////////////
// A callback that throws: the returned future holds the first exception, the
// callback is still called for all futures.
template <typename MakeFuture>
void test_when_each_throwing_callback(MakeFuture&& make_future)
{
    unsigned calls = 0;
    auto callback = [&calls](hpx::future<unsigned> fut) {
        ++calls;

        unsigned const id = fut.get();
        if (id != 0)
        {
            throw std::runtime_error("callback " + std::to_string(id));
        }
    };

    auto expect_exception = [&calls](auto&& f) {
        std::string what;
        try
        {
            f();
        }
        catch (std::runtime_error const& e)
        {
            what = e.what();
        }
        HPX_TEST_EQ(what, std::string("callback 1"));
        HPX_TEST_EQ(calls, 3u);
        calls = 0;
    };

    auto make_futures = [&]() {
        std::vector<hpx::future<unsigned>> futures;
        for (unsigned i = 0; i != 3; ++i)
        {
            futures.push_back(make_future(i));
        }
        return futures;
    };

    // when_each itself must not throw, the exception is in the future
    {
        hpx::future<void> f = hpx::when_each(callback, make_futures());
        expect_exception([&] { f.get(); });
    }
    {
        auto futures = make_futures();
        auto f = hpx::when_each(callback, futures.begin(), futures.end());
        expect_exception([&] { f.get(); });
    }
    {
        auto futures = make_futures();
        auto f = hpx::when_each_n(callback, futures.begin(), futures.size());
        expect_exception([&] { f.get(); });
    }
    {
        hpx::future<void> f = hpx::when_each(
            callback, make_future(0u), make_future(1u), make_future(2u));
        expect_exception([&] { f.get(); });
    }
    expect_exception([&] { hpx::wait_each(callback, make_futures()); });
}

// The callback throws while a later future is still pending: the exception must
// be kept until that future was handled.
template <typename WhenEach>
void test_when_each_throwing_callback_pending(WhenEach&& when_each)
{
    std::atomic<unsigned> calls(0);
    auto callback = [&calls](hpx::future<unsigned> fut) {
        ++calls;
        if (fut.get() == 0)
        {
            throw std::runtime_error("callback 0");
        }
    };

    hpx::promise<unsigned> p;
    std::vector<hpx::future<unsigned>> futures;
    futures.push_back(hpx::make_ready_future(0u));
    futures.push_back(p.get_future());
    hpx::future<void> f = when_each(callback, std::move(futures));

    // the callback has thrown, but there is one more future to wait for
    HPX_TEST_EQ(calls.load(), 1u);
    HPX_TEST(!f.is_ready());

    p.set_value(1);

    std::string what;
    try
    {
        f.get();
    }
    catch (std::runtime_error const& e)
    {
        what = e.what();
    }
    HPX_TEST_EQ(what, std::string("callback 0"));
    HPX_TEST_EQ(calls.load(), 2u);
}

// The same for wait_each, which returns only after the later future was handled.
template <typename WaitEach>
void test_wait_each_throwing_callback_pending(
    std::string const& expected, WaitEach&& wait_each)
{
    std::atomic<unsigned> calls(0);
    auto callback = [&calls](hpx::future<unsigned> fut) {
        ++calls;
        if (fut.get() == 0)
        {
            throw std::runtime_error("callback 0");
        }
    };

    hpx::promise<unsigned> p;
    std::vector<hpx::future<unsigned>> futures;
    futures.push_back(hpx::make_ready_future(0u));
    futures.push_back(p.get_future());
    hpx::future<void> f =
        hpx::async([&] { wait_each(callback, std::move(futures)); });

    while (calls == 0 && !f.is_ready())
    {
        hpx::this_thread::yield();
    }
    HPX_TEST_EQ(calls.load(), 1u);
    // give a wait_each that doesn't wait the time to return
    HPX_TEST(f.wait_for(std::chrono::milliseconds(50)) ==
        hpx::future_status::timeout);

    p.set_value(1);

    std::string what;
    try
    {
        f.get();
    }
    catch (std::runtime_error const& e)
    {
        what = e.what();
    }
    HPX_TEST_EQ(what, expected);
    HPX_TEST_EQ(calls.load(), 2u);
}

// wait_each and wait_each_n rethrow the first exception, the nothrow versions
// ignore it. All of them handle all futures.
void test_wait_each_throwing_callback()
{
    unsigned calls = 0;
    auto callback = [&calls](hpx::future<unsigned> fut) {
        ++calls;
        throw std::runtime_error("callback " + std::to_string(fut.get()));
    };

    auto make_futures = [] {
        std::vector<hpx::future<unsigned>> futures;
        for (unsigned i = 0; i != 3; ++i)
        {
            futures.push_back(hpx::make_ready_future(i));
        }
        return futures;
    };

    auto expect_result = [&calls](std::string const& expected, auto&& f) {
        std::string what;
        try
        {
            f();
        }
        catch (std::runtime_error const& e)
        {
            what = e.what();
        }
        HPX_TEST_EQ(what, expected);
        HPX_TEST_EQ(calls, 3u);
        calls = 0;
    };

    auto futures = make_futures();
    expect_result("callback 0",
        [&] { hpx::wait_each(callback, futures.begin(), futures.end()); });

    futures = make_futures();
    expect_result("callback 0",
        [&] { hpx::wait_each_n(callback, futures.begin(), futures.size()); });

    futures = make_futures();
    expect_result("", [&] {
        hpx::wait_each_nothrow(callback, futures.begin(), futures.end());
    });

    futures = make_futures();
    expect_result("", [&] {
        hpx::wait_each_n_nothrow(callback, futures.begin(), futures.size());
    });
}

void test_when_each_throwing_callback()
{
    using futures_type = std::vector<hpx::future<unsigned>>;

    test_when_each_throwing_callback_pending(
        [](auto& callback, futures_type futures) {
            return hpx::when_each(
                callback, std::move(futures[0]), std::move(futures[1]));
        });
    test_when_each_throwing_callback_pending(
        [](auto& callback, futures_type futures) {
            return hpx::when_each(callback, std::move(futures));
        });
    test_when_each_throwing_callback_pending(
        [](auto& callback, futures_type futures) {
            return hpx::when_each(callback, futures.begin(), futures.end());
        });
    test_when_each_throwing_callback_pending(
        [](auto& callback, futures_type futures) {
            return hpx::when_each_n(callback, futures.begin(), futures.size());
        });

    test_wait_each_throwing_callback_pending(
        "callback 0", [](auto& callback, futures_type futures) {
            hpx::wait_each(callback, futures.begin(), futures.end());
        });
    test_wait_each_throwing_callback_pending(
        "callback 0", [](auto& callback, futures_type futures) {
            hpx::wait_each_n(callback, futures.begin(), futures.size());
        });
    test_wait_each_throwing_callback_pending(
        "", [](auto& callback, futures_type futures) {
            hpx::wait_each_nothrow(callback, futures.begin(), futures.end());
        });
    test_wait_each_throwing_callback_pending(
        "", [](auto& callback, futures_type futures) {
            hpx::wait_each_n_nothrow(callback, futures.begin(), futures.size());
        });

    test_wait_each_throwing_callback();

    test_when_each_throwing_callback(
        [](unsigned i) { return hpx::make_ready_future(i); });
    test_when_each_throwing_callback([](unsigned i) {
        return hpx::make_ready_future_after(std::chrono::milliseconds(50), i);
    });
}

using hpx::program_options::options_description;
using hpx::program_options::variables_map;

using hpx::future;

int hpx_main(variables_map&)
{
    {
        test_when_each_from_list<std::vector<future<unsigned>>>();

        test_when_each_from_list_iterators<std::vector<future<unsigned>>>();
        test_when_each_from_list_iterators<std::list<future<unsigned>>>();
        test_when_each_from_list_iterators<std::deque<future<unsigned>>>();

        test_when_each_n_from_list_iterators<std::vector<future<unsigned>>>();
        test_when_each_n_from_list_iterators<std::list<future<unsigned>>>();
        test_when_each_n_from_list_iterators<std::deque<future<unsigned>>>();

        test_when_each_one_future();
        test_when_each_two_futures();
        test_when_each_three_futures();
        test_when_each_four_futures();
        test_when_each_five_futures();

        test_when_each_late_future();

        test_when_each_deferred_futures();

        test_when_each_throwing_callback();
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
