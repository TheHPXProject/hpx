//  Copyright (C) 2012-2022 Hartmut Kaiser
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

#include <chrono>
#include <deque>
#include <forward_list>
#include <list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
int make_int_slowly()
{
    hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    return 42;
}

void test_when_all_from_list()
{
    unsigned const count = 10;
    std::vector<hpx::future<int>> futures;
    for (unsigned j = 0; j < count; ++j)
    {
        hpx::lcos::local::futures_factory<int()> task(make_int_slowly);
        futures.push_back(task.get_future());
        task.post();
    }

    auto r = hpx::when_all(futures);
    auto result = r.get();

    HPX_TEST_EQ(futures.size(), result.size());
    for (auto const& f : futures)
        HPX_TEST(!f.valid());
    for (auto const& r : result)
        HPX_TEST(r.is_ready());
}

void test_when_all_from_list_iterators()
{
    unsigned const count = 10;

    std::vector<hpx::future<int>> futures;
    for (unsigned j = 0; j < count; ++j)
    {
        hpx::lcos::local::futures_factory<int()> task(make_int_slowly);
        futures.push_back(task.get_future());
        task.post();
    }

    auto r = hpx::when_all(futures.begin(), futures.end());
    auto result = r.get();

    HPX_TEST_EQ(futures.size(), result.size());
    for (auto const& f : futures)
        HPX_TEST(!f.valid());
    for (auto const& r : result)
        HPX_TEST(r.is_ready());
}

void test_when_all_one_future()
{
    hpx::lcos::local::futures_factory<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    pt1.post();

    typedef hpx::tuple<hpx::future<int>> result_type;
    hpx::future<result_type> r = hpx::when_all(f1);

    result_type result = r.get();

    HPX_TEST(!f1.valid());

    HPX_TEST(hpx::get<0>(result).is_ready());
}

void test_when_all_two_futures()
{
    hpx::lcos::local::futures_factory<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    pt1.post();
    hpx::lcos::local::futures_factory<int()> pt2(make_int_slowly);
    hpx::future<int> f2 = pt2.get_future();
    pt2.post();

    typedef hpx::tuple<hpx::future<int>, hpx::future<int>> result_type;
    hpx::future<result_type> r = hpx::when_all(f1, f2);

    result_type result = r.get();

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());

    HPX_TEST(hpx::get<0>(result).is_ready());
    HPX_TEST(hpx::get<1>(result).is_ready());
}

void test_when_all_three_futures()
{
    hpx::lcos::local::futures_factory<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    pt1.post();
    hpx::lcos::local::futures_factory<int()> pt2(make_int_slowly);
    hpx::future<int> f2 = pt2.get_future();
    pt2.post();
    hpx::lcos::local::futures_factory<int()> pt3(make_int_slowly);
    hpx::future<int> f3 = pt3.get_future();
    pt3.post();

    typedef hpx::tuple<hpx::future<int>, hpx::future<int>, hpx::future<int>>
        result_type;
    hpx::future<result_type> r = hpx::when_all(f1, f2, f3);

    result_type result = r.get();

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());
    HPX_TEST(!f3.valid());

    HPX_TEST(hpx::get<0>(result).is_ready());
    HPX_TEST(hpx::get<1>(result).is_ready());
    HPX_TEST(hpx::get<2>(result).is_ready());
}

void test_when_all_four_futures()
{
    hpx::lcos::local::futures_factory<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    pt1.post();
    hpx::lcos::local::futures_factory<int()> pt2(make_int_slowly);
    hpx::future<int> f2 = pt2.get_future();
    pt2.post();
    hpx::lcos::local::futures_factory<int()> pt3(make_int_slowly);
    hpx::future<int> f3 = pt3.get_future();
    pt3.post();
    hpx::lcos::local::futures_factory<int()> pt4(make_int_slowly);
    hpx::future<int> f4 = pt4.get_future();
    pt4.post();

    typedef hpx::tuple<hpx::future<int>, hpx::future<int>, hpx::future<int>,
        hpx::future<int>>
        result_type;
    hpx::future<result_type> r = hpx::when_all(f1, f2, f3, f4);

    result_type result = r.get();

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());
    HPX_TEST(!f3.valid());
    HPX_TEST(!f4.valid());

    HPX_TEST(hpx::get<0>(result).is_ready());
    HPX_TEST(hpx::get<1>(result).is_ready());
    HPX_TEST(hpx::get<2>(result).is_ready());
    HPX_TEST(hpx::get<3>(result).is_ready());
}

void test_when_all_five_futures()
{
    hpx::lcos::local::futures_factory<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    pt1.post();
    hpx::lcos::local::futures_factory<int()> pt2(make_int_slowly);
    hpx::future<int> f2 = pt2.get_future();
    pt2.post();
    hpx::lcos::local::futures_factory<int()> pt3(make_int_slowly);
    hpx::future<int> f3 = pt3.get_future();
    pt3.post();
    hpx::lcos::local::futures_factory<int()> pt4(make_int_slowly);
    hpx::future<int> f4 = pt4.get_future();
    pt4.post();
    hpx::lcos::local::futures_factory<int()> pt5(make_int_slowly);
    hpx::future<int> f5 = pt5.get_future();
    pt5.post();

    typedef hpx::tuple<hpx::future<int>, hpx::future<int>, hpx::future<int>,
        hpx::future<int>, hpx::future<int>>
        result_type;
    hpx::future<result_type> r = hpx::when_all(f1, f2, f3, f4, f5);

    result_type result = r.get();

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());
    HPX_TEST(!f3.valid());
    HPX_TEST(!f4.valid());
    HPX_TEST(!f5.valid());

    HPX_TEST(hpx::get<0>(result).is_ready());
    HPX_TEST(hpx::get<1>(result).is_ready());
    HPX_TEST(hpx::get<2>(result).is_ready());
    HPX_TEST(hpx::get<3>(result).is_ready());
    HPX_TEST(hpx::get<4>(result).is_ready());
}

void test_when_all_late_futures()
{
    hpx::lcos::local::futures_factory<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    pt1.post();
    hpx::lcos::local::futures_factory<int()> pt2(make_int_slowly);
    hpx::future<int> f2 = pt2.get_future();

    typedef hpx::tuple<hpx::future<int>, hpx::future<int>> result_type;
    hpx::future<result_type> r = hpx::when_all(f1, f2);

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());

    pt2.post();

    result_type result = r.get();

    HPX_TEST(hpx::get<0>(result).is_ready());
    HPX_TEST(hpx::get<1>(result).is_ready());
}

void test_when_all_deferred_futures()
{
    hpx::future<int> f1 = hpx::async(hpx::launch::deferred, &make_int_slowly);
    hpx::future<int> f2 = hpx::async(hpx::launch::deferred, &make_int_slowly);

    typedef hpx::tuple<hpx::future<int>, hpx::future<int>> result_type;
    hpx::future<result_type> r = hpx::when_all(f1, f2);

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());

    result_type result = r.get();

    HPX_TEST(hpx::get<0>(result).is_ready());
    HPX_TEST(hpx::get<1>(result).is_ready());
}

void test_when_all_from_forward_list()
{
    std::forward_list<hpx::future<int>> futures;
    futures.push_front(hpx::make_ready_future(3));
    futures.push_front(hpx::make_ready_future(2));
    futures.push_front(hpx::make_ready_future(1));

    std::forward_list<hpx::future<int>> result =
        hpx::when_all(std::move(futures)).get();

    int expected = 1;
    for (hpx::future<int>& f : result)
    {
        HPX_TEST(f.is_ready());
        HPX_TEST_EQ(f.get(), expected);
        ++expected;
    }
    HPX_TEST_EQ(expected, 4);
}

// an lvalue range of shared futures is copied, the source stays valid
void test_when_all_from_forward_list_of_shared_futures()
{
    std::forward_list<hpx::shared_future<int>> futures;
    futures.push_front(hpx::make_ready_future(3));
    futures.push_front(hpx::make_ready_future(2));
    futures.push_front(hpx::make_ready_future(1));

    std::forward_list<hpx::shared_future<int>> result =
        hpx::when_all(futures).get();

    int expected = 1;
    for (hpx::shared_future<int>& f : result)
    {
        HPX_TEST(f.is_ready());
        HPX_TEST_EQ(f.get(), expected);
        ++expected;
    }
    HPX_TEST_EQ(expected, 4);

    expected = 1;
    for (hpx::shared_future<int>& f : futures)
    {
        HPX_TEST(f.valid());
        HPX_TEST_EQ(f.get(), expected);
        ++expected;
    }
    HPX_TEST_EQ(expected, 4);
}

void test_when_all_from_empty_forward_list()
{
    std::forward_list<hpx::future<int>> futures;

    std::forward_list<hpx::future<int>> result =
        hpx::when_all(std::move(futures)).get();

    HPX_TEST(result.empty());
}

///////////////////////////////////////////////////////////////////////////////
using hpx::program_options::options_description;
using hpx::program_options::variables_map;

using hpx::future;

int hpx_main(variables_map&)
{
    {
        test_when_all_from_list();
        test_when_all_from_list_iterators();
        test_when_all_one_future();
        test_when_all_two_futures();
        test_when_all_three_futures();
        test_when_all_four_futures();
        test_when_all_five_futures();
        test_when_all_late_futures();
        test_when_all_deferred_futures();
        test_when_all_from_forward_list();
        test_when_all_from_forward_list_of_shared_futures();
        test_when_all_from_empty_forward_list();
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
