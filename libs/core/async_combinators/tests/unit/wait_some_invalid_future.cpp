//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::wait_any and hpx::wait_some (and their _nothrow versions) used to
// dereference the missing shared state of an invalid future, crashing with a
// segmentation fault. An invalid future (default-constructed, or consumed by
// get()) counts as ready without an exception, as in hpx::when_some.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

// a future that was valid and was consumed by get()
hpx::future<int> make_consumed_future()
{
    hpx::future<int> f = hpx::make_ready_future(7);
    HPX_TEST_EQ(f.get(), 7);
    HPX_TEST(!f.valid());
    return f;
}

void test_wait_any_default_constructed()
{
    // the invalid future satisfies wait_any, the valid one is not touched
    hpx::promise<int> p;
    std::vector<hpx::future<int>> v;
    v.push_back(hpx::future<int>());
    v.push_back(p.get_future());

    hpx::wait_any(v);
    HPX_TEST(!v[1].is_ready());    // deterministic: p is not set yet

    hpx::wait_any(v.begin(), v.end());
    HPX_TEST(!v[1].is_ready());

    p.set_value(42);
    HPX_TEST_EQ(v[1].get(), 42);
}

void test_wait_any_consumed()
{
    // the common loop: wait for any future, consume the ready one, wait again
    hpx::promise<int> p;
    std::vector<hpx::future<int>> v;
    v.push_back(hpx::make_ready_future(1));
    v.push_back(p.get_future());

    hpx::wait_any(v);
    HPX_TEST(v[0].is_ready());
    HPX_TEST(!v[1].is_ready());    // deterministic: p is not set yet

    HPX_TEST_EQ(v[0].get(), 1);
    HPX_TEST(!v[0].valid());

    // a consumed and a pending future: the consumed one satisfies wait_any
    hpx::wait_any(v);
    HPX_TEST(!v[1].is_ready());

    p.set_value(2);
    HPX_TEST_EQ(v[1].get(), 2);

    // only consumed futures left
    hpx::wait_any(v);
    HPX_TEST(!v[0].valid() && !v[1].valid());
}

void test_wait_some()
{
    // n == 2: the valid future is waited for as well
    {
        std::vector<hpx::future<int>> v;
        v.push_back(hpx::future<int>());
        v.push_back(hpx::async([] { return 3; }));

        hpx::wait_some(2, v);
        HPX_TEST(v[1].is_ready());
        HPX_TEST_EQ(v[1].get(), 3);
    }
    {
        std::vector<hpx::future<int>> v;
        v.push_back(make_consumed_future());
        v.push_back(hpx::async([] { return 4; }));

        hpx::wait_some(2, v.begin(), v.end());
        HPX_TEST(v[1].is_ready());
        HPX_TEST_EQ(v[1].get(), 4);
    }

    // n == 1: the invalid future satisfies wait_some
    {
        hpx::promise<int> p;
        std::vector<hpx::future<int>> v;
        v.push_back(make_consumed_future());
        v.push_back(p.get_future());

        hpx::wait_some(1, v);
        HPX_TEST(!v[1].is_ready());

        p.set_value(5);
        HPX_TEST_EQ(v[1].get(), 5);
    }

    // the exception of a valid future is still reported
    {
        std::vector<hpx::future<int>> v;
        v.push_back(hpx::future<int>());
        v.push_back(hpx::make_exceptional_future<int>(
            std::runtime_error("wait_some_invalid_future")));

        bool caught = false;
        try
        {
            hpx::wait_some(2, v);
        }
        catch (std::runtime_error const& e)
        {
            caught = true;

            // exactly the stored exception, not a derived type such as
            // hpx::exception
            HPX_TEST(typeid(e) == typeid(std::runtime_error));
            HPX_TEST_EQ(
                std::string(e.what()), std::string("wait_some_invalid_future"));
        }
        HPX_TEST(caught);
    }
}

void test_wait_some_nothrow()
{
    {
        std::vector<hpx::future<int>> v;
        v.push_back(hpx::future<int>());
        v.push_back(hpx::async([] { return 6; }));

        // no exception among the futures
        HPX_TEST(!hpx::wait_some_nothrow(2, v));
        HPX_TEST_EQ(v[1].get(), 6);
    }
    {
        std::vector<hpx::future<int>> v;
        v.push_back(make_consumed_future());
        v.push_back(hpx::async([] { return 7; }));

        HPX_TEST(!hpx::wait_some_nothrow(2, v.begin(), v.end()));
        HPX_TEST_EQ(v[1].get(), 7);
    }
    {
        // an invalid future has no exception, an exceptional one does
        std::vector<hpx::future<int>> v;
        v.push_back(hpx::future<int>());
        v.push_back(hpx::make_exceptional_future<int>(
            std::runtime_error("wait_some_invalid_future")));

        HPX_TEST(hpx::wait_some_nothrow(2, v));
    }
    {
        std::vector<hpx::future<int>> v;
        v.push_back(hpx::future<int>());
        v.push_back(make_consumed_future());

        HPX_TEST(!hpx::wait_any_nothrow(v));
        HPX_TEST(!hpx::wait_some_nothrow(2, v));
    }
}

void test_variadic()
{
    {
        hpx::promise<int> p;
        hpx::future<int> invalid;
        hpx::future<int> pending = p.get_future();

        hpx::wait_any(invalid, pending);
        HPX_TEST(!pending.is_ready());

        p.set_value(8);
        HPX_TEST_EQ(pending.get(), 8);
    }
    {
        hpx::future<int> consumed = make_consumed_future();
        hpx::future<int> valid = hpx::async([] { return 9; });

        hpx::wait_some(2, consumed, valid);
        HPX_TEST(valid.is_ready());
        HPX_TEST_EQ(valid.get(), 9);
    }
    {
        hpx::future<int> invalid;
        hpx::future<int> consumed = make_consumed_future();

        HPX_TEST(!hpx::wait_some_nothrow(2, invalid, consumed));
    }
}

int hpx_main()
{
    test_wait_any_default_constructed();
    test_wait_any_consumed();
    test_wait_some();
    test_wait_some_nothrow();
    test_variadic();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
