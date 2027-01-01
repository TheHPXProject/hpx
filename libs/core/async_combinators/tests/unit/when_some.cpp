//  Copyright (C) 2012-2022 Hartmut Kaiser
//  (C) Copyright 2008-10 Anthony Williams
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See
//  accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <forward_list>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
int make_int_slowly()
{
    hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    return 42;
}

void test_wait_for_two_out_of_five_futures()
{
    unsigned const count = 2;

    hpx::packaged_task<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    hpx::packaged_task<int()> pt2(make_int_slowly);
    hpx::future<int> f2 = pt2.get_future();
    pt2();
    hpx::packaged_task<int()> pt3(make_int_slowly);
    hpx::future<int> f3 = pt3.get_future();
    hpx::packaged_task<int()> pt4(make_int_slowly);
    hpx::future<int> f4 = pt4.get_future();
    pt4();
    hpx::packaged_task<int()> pt5(make_int_slowly);
    hpx::future<int> f5 = pt5.get_future();

    typedef hpx::when_some_result<hpx::tuple<hpx::future<int>, hpx::future<int>,
        hpx::future<int>, hpx::future<int>, hpx::future<int>>>
        result_type;
    hpx::future<result_type> r = hpx::when_some(count, f1, f2, f3, f4, f5);

    result_type result = r.get();

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());
    HPX_TEST(!f3.valid());
    HPX_TEST(!f4.valid());
    HPX_TEST(!f5.valid());

    HPX_TEST_EQ(result.indices.size(), count);
    HPX_TEST(!hpx::get<0>(result.futures).is_ready());
    HPX_TEST(hpx::get<1>(result.futures).is_ready());
    HPX_TEST(!hpx::get<2>(result.futures).is_ready());
    HPX_TEST(hpx::get<3>(result.futures).is_ready());
    HPX_TEST(!hpx::get<4>(result.futures).is_ready());
}

void test_wait_for_three_out_of_five_futures()
{
    unsigned const count = 3;

    hpx::packaged_task<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    pt1();
    hpx::packaged_task<int()> pt2(make_int_slowly);
    hpx::future<int> f2 = pt2.get_future();
    hpx::packaged_task<int()> pt3(make_int_slowly);
    hpx::future<int> f3 = pt3.get_future();
    pt3();
    hpx::packaged_task<int()> pt4(make_int_slowly);
    hpx::future<int> f4 = pt4.get_future();
    hpx::packaged_task<int()> pt5(make_int_slowly);
    hpx::future<int> f5 = pt5.get_future();
    pt5();

    typedef hpx::when_some_result<hpx::tuple<hpx::future<int>, hpx::future<int>,
        hpx::future<int>, hpx::future<int>, hpx::future<int>>>
        result_type;
    hpx::future<result_type> r = hpx::when_some(count, f1, f2, f3, f4, f5);

    result_type result = r.get();

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());
    HPX_TEST(!f3.valid());
    HPX_TEST(!f4.valid());
    HPX_TEST(!f5.valid());

    HPX_TEST_EQ(result.indices.size(), count);
    HPX_TEST(hpx::get<0>(result.futures).is_ready());
    HPX_TEST(!hpx::get<1>(result.futures).is_ready());
    HPX_TEST(hpx::get<2>(result.futures).is_ready());
    HPX_TEST(!hpx::get<3>(result.futures).is_ready());
    HPX_TEST(hpx::get<4>(result.futures).is_ready());
}

void test_wait_for_two_out_of_five_late_futures()
{
    unsigned const count = 2;

    hpx::packaged_task<int()> pt1(make_int_slowly);
    hpx::future<int> f1 = pt1.get_future();
    hpx::packaged_task<int()> pt2(make_int_slowly);
    hpx::future<int> f2 = pt2.get_future();
    hpx::packaged_task<int()> pt3(make_int_slowly);
    hpx::future<int> f3 = pt3.get_future();
    hpx::packaged_task<int()> pt4(make_int_slowly);
    hpx::future<int> f4 = pt4.get_future();
    hpx::packaged_task<int()> pt5(make_int_slowly);
    hpx::future<int> f5 = pt5.get_future();

    typedef hpx::when_some_result<hpx::tuple<hpx::future<int>, hpx::future<int>,
        hpx::future<int>, hpx::future<int>, hpx::future<int>>>
        result_type;
    hpx::future<result_type> r = hpx::when_some(count, f1, f2, f3, f4, f5);

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());
    HPX_TEST(!f3.valid());
    HPX_TEST(!f4.valid());
    HPX_TEST(!f5.valid());

    pt2();
    pt4();

    result_type result = r.get();

    HPX_TEST_EQ(result.indices.size(), count);
    HPX_TEST(!hpx::get<0>(result.futures).is_ready());
    HPX_TEST(hpx::get<1>(result.futures).is_ready());
    HPX_TEST(!hpx::get<2>(result.futures).is_ready());
    HPX_TEST(hpx::get<3>(result.futures).is_ready());
    HPX_TEST(!hpx::get<4>(result.futures).is_ready());
}

void test_wait_for_two_out_of_five_deferred_futures()
{
    unsigned const count = 2;

    hpx::future<int> f1 = hpx::async(hpx::launch::deferred, &make_int_slowly);
    hpx::future<int> f2 = hpx::async(hpx::launch::deferred, &make_int_slowly);
    hpx::future<int> f3 = hpx::async(hpx::launch::deferred, &make_int_slowly);
    hpx::future<int> f4 = hpx::async(hpx::launch::deferred, &make_int_slowly);
    hpx::future<int> f5 = hpx::async(hpx::launch::deferred, &make_int_slowly);

    typedef hpx::when_some_result<hpx::tuple<hpx::future<int>, hpx::future<int>,
        hpx::future<int>, hpx::future<int>, hpx::future<int>>>
        result_type;
    hpx::future<result_type> r = hpx::when_some(count, f1, f2, f3, f4, f5);

    HPX_TEST(!f1.valid());
    HPX_TEST(!f2.valid());
    HPX_TEST(!f3.valid());
    HPX_TEST(!f4.valid());
    HPX_TEST(!f5.valid());

    result_type result = r.get();

    HPX_TEST_EQ(result.indices.size(), count);
    HPX_TEST(hpx::get<0>(result.futures).is_ready());
    HPX_TEST(hpx::get<1>(result.futures).is_ready());
    HPX_TEST(!hpx::get<2>(result.futures).is_ready());
    HPX_TEST(!hpx::get<3>(result.futures).is_ready());
    HPX_TEST(!hpx::get<4>(result.futures).is_ready());
}

void test_wait_for_either_of_two_futures_list_1()
{
    std::vector<hpx::future<int>> futures;
    hpx::packaged_task<int()> pt1(make_int_slowly);
    futures.push_back(pt1.get_future());
    hpx::packaged_task<int()> pt2(make_int_slowly);
    futures.push_back(pt2.get_future());

    pt1();

    auto r = hpx::when_some(1u, futures);
    auto raw = r.get();

    HPX_TEST_EQ(raw.indices.size(), 1u);
    HPX_TEST_EQ(raw.indices[0], 0u);

    auto t = std::move(raw.futures);

    HPX_TEST(!futures.front().valid());
    HPX_TEST(!futures.back().valid());

    HPX_TEST(t.front().is_ready());
    HPX_TEST_EQ(t.front().get(), 42);
}

void test_wait_for_either_of_two_futures_list_2()
{
    std::vector<hpx::future<int>> futures;
    hpx::packaged_task<int()> pt1(make_int_slowly);
    futures.push_back(pt1.get_future());
    hpx::packaged_task<int()> pt2(make_int_slowly);
    futures.push_back(pt2.get_future());

    pt2();

    auto r = hpx::when_some(1u, futures);
    auto raw = r.get();

    HPX_TEST_EQ(raw.indices.size(), 1u);
    HPX_TEST_EQ(raw.indices[0], 1u);

    auto t = std::move(raw.futures);

    HPX_TEST(!futures.front().valid());
    HPX_TEST(!futures.back().valid());

    HPX_TEST(t.back().is_ready());
    HPX_TEST_EQ(t.back().get(), 42);
}

void test_wait_for_either_of_five_futures_1_from_list()
{
    std::vector<hpx::future<int>> futures;

    hpx::packaged_task<int()> pt1(make_int_slowly);
    hpx::future<int> f1(pt1.get_future());
    futures.push_back(std::move(f1));
    hpx::packaged_task<int()> pt2(make_int_slowly);
    hpx::future<int> f2(pt2.get_future());
    futures.push_back(std::move(f2));
    hpx::packaged_task<int()> pt3(make_int_slowly);
    hpx::future<int> f3(pt3.get_future());
    futures.push_back(std::move(f3));
    hpx::packaged_task<int()> pt4(make_int_slowly);
    hpx::future<int> f4(pt4.get_future());
    futures.push_back(std::move(f4));
    hpx::packaged_task<int()> pt5(make_int_slowly);
    hpx::future<int> f5(pt5.get_future());
    futures.push_back(std::move(f5));

    pt1();
    pt5();

    auto r = hpx::when_some(2u, futures);
    auto raw = r.get();

    HPX_TEST_EQ(raw.indices[0], 0u);
    HPX_TEST_EQ(raw.indices[1], 4u);

    auto t = std::move(raw.futures);

    HPX_TEST(!f1.valid());    // NOLINT
    HPX_TEST(!f2.valid());    // NOLINT
    HPX_TEST(!f3.valid());    // NOLINT
    HPX_TEST(!f4.valid());    // NOLINT
    HPX_TEST(!f5.valid());    // NOLINT

    HPX_TEST(t.front().is_ready());
    HPX_TEST_EQ(t.front().get(), 42);
}

void test_wait_for_either_of_five_futures_1_from_list_iterators()
{
    std::vector<hpx::future<int>> futures;

    hpx::packaged_task<int()> pt1(make_int_slowly);
    hpx::future<int> f1(pt1.get_future());
    futures.push_back(std::move(f1));
    hpx::packaged_task<int()> pt2(make_int_slowly);
    hpx::future<int> f2(pt2.get_future());
    futures.push_back(std::move(f2));
    hpx::packaged_task<int()> pt3(make_int_slowly);
    hpx::future<int> f3(pt3.get_future());
    futures.push_back(std::move(f3));
    hpx::packaged_task<int()> pt4(make_int_slowly);
    hpx::future<int> f4(pt4.get_future());
    futures.push_back(std::move(f4));
    hpx::packaged_task<int()> pt5(make_int_slowly);
    hpx::future<int> f5(pt5.get_future());
    futures.push_back(std::move(f5));

    pt1();
    pt3();
    pt5();

    auto r = hpx::when_some(3u, futures.begin(), futures.end());
    auto raw = r.get();

    HPX_TEST_EQ(raw.indices[0], 0u);
    HPX_TEST_EQ(raw.indices[1], 2u);
    HPX_TEST_EQ(raw.indices[2], 4u);

    auto t = std::move(raw.futures);

    HPX_TEST(!f1.valid());    // NOLINT
    HPX_TEST(!f2.valid());    // NOLINT
    HPX_TEST(!f3.valid());    // NOLINT
    HPX_TEST(!f4.valid());    // NOLINT
    HPX_TEST(!f5.valid());    // NOLINT

    HPX_TEST(t.front().is_ready());
    HPX_TEST_EQ(t.front().get(), 42);
}

// the indices count the futures of all arguments in order, also the ones
// inside of ranges
void test_when_some_indices_across_ranges()
{
    {
        hpx::promise<int> p1;
        hpx::promise<int> p2;

        std::vector<hpx::future<int>> futures;
        futures.push_back(p1.get_future());
        futures.push_back(p2.get_future());

        auto raw =
            hpx::when_some(1u, futures, hpx::make_ready_future(42)).get();
        HPX_TEST_EQ(raw.indices.size(), 1u);
        HPX_TEST_EQ(raw.indices[0], 2u);

        p1.set_value(1);
        p2.set_value(2);
    }

    {
        std::vector<hpx::future<int>> futures1;
        futures1.push_back(hpx::make_ready_future(1));
        std::vector<hpx::future<int>> futures2;
        futures2.push_back(hpx::make_ready_future(2));

        auto raw = hpx::when_some(2u, futures1, futures2).get();
        HPX_TEST_EQ(raw.indices.size(), 2u);
        HPX_TEST_EQ(raw.indices[0], 0u);
        HPX_TEST_EQ(raw.indices[1], 1u);
    }
}

// n is compared with the number of futures, also the ones inside of ranges,
// too large an n gives an exceptional future right away
void test_when_some_count_across_ranges()
{
    {
        std::vector<hpx::future<int>> futures;
        futures.push_back(hpx::make_ready_future(1));
        futures.push_back(hpx::make_ready_future(2));
        futures.push_back(hpx::make_ready_future(3));

        auto raw = hpx::when_some(3u, futures, hpx::make_ready_future(4)).get();
        HPX_TEST_EQ(raw.indices.size(), 3u);
    }

    auto test_bad_parameter = [](auto&& f) {
        HPX_TEST(f.is_ready());
        HPX_TEST(f.has_exception());

        bool caught_exception = false;
        try
        {
            f.get();
        }
        catch (hpx::exception const& e)
        {
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
            caught_exception = true;
        }
        HPX_TEST(caught_exception);
    };

    {
        std::vector<hpx::future<int>> futures1;
        std::vector<hpx::future<int>> futures2;
        test_bad_parameter(hpx::when_some(1u, futures1, futures2));
    }

    {
        std::vector<hpx::future<int>> futures;
        test_bad_parameter(
            hpx::when_some(2u, futures, hpx::make_ready_future(1)));
    }
}

// a std::forward_list has no size() member function
void test_when_some_from_forward_list()
{
    auto make_futures = [] {
        std::forward_list<hpx::future<int>> futures;
        for (int i = 4; i != 0; --i)
        {
            futures.push_front(hpx::make_ready_future(i));
        }
        return futures;
    };

    {
        auto futures = make_futures();
        auto raw = hpx::when_some(2u, std::move(futures)).get();

        HPX_TEST_EQ(raw.indices.size(), 2u);
        HPX_TEST(raw.indices[0] < 4u);
        HPX_TEST(raw.indices[1] < 4u);
        HPX_TEST_NEQ(raw.indices[0], raw.indices[1]);

        int expected = 1;
        for (hpx::future<int>& f : raw.futures)
        {
            HPX_TEST(f.is_ready());
            HPX_TEST_EQ(f.get(), expected);
            ++expected;
        }
        HPX_TEST_EQ(expected, 5);
    }

    HPX_TEST_EQ(hpx::when_some(4u, make_futures()).get().indices.size(), 4u);

    {
        auto futures = make_futures();
        auto f = hpx::when_some(5u, std::move(futures));
        HPX_TEST(f.is_ready());
        HPX_TEST(f.has_exception());

        bool caught_exception = false;
        try
        {
            f.get();
        }
        catch (hpx::exception const& e)
        {
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
            caught_exception = true;
        }
        HPX_TEST(caught_exception);
    }
}

///////////////////////////////////////////////////////////////////////////////
using hpx::program_options::options_description;
using hpx::program_options::variables_map;

using hpx::future;

void test_when_some_concurrent_completion()
{
    constexpr std::size_t count = 8;
    for (std::size_t ready : {0u, 2u, 8u})
    {
        for (int iteration = 0; iteration < 24; ++iteration)
        {
            std::vector<hpx::promise<void>> promises(count);
            std::vector<hpx::future<void>> futures;
            for (auto& promise : promises)
            {
                futures.push_back(promise.get_future());
            }
            for (std::size_t i = 0; i < ready; ++i)
            {
                promises[i].set_value();
            }

            hpx::latch start(static_cast<std::ptrdiff_t>(count - ready + 1));
            std::vector<hpx::future<void>> producers;
            for (std::size_t i = ready; i < count; ++i)
            {
                producers.push_back(hpx::async([&, i] {
                    start.arrive_and_wait();
                    if (i == count - 1)
                        promises[i].set_exception(std::make_exception_ptr(
                            std::runtime_error("test")));
                    else
                        promises[i].set_value();
                }));
            }
            auto result = hpx::when_some(4, std::move(futures));
            start.arrive_and_wait();
            auto completed = result.get();
            HPX_TEST_EQ(completed.indices.size(), std::size_t(4));
            std::sort(completed.indices.begin(), completed.indices.end());
            HPX_TEST(std::adjacent_find(completed.indices.begin(),
                         completed.indices.end()) == completed.indices.end());
            for (auto const index : completed.indices)
            {
                HPX_TEST_LT(index, count);
                if (index < count)
                    HPX_TEST(completed.futures[index].is_ready());
            }
            for (auto& producer : producers)
                producer.get();
            if (ready != count)
                HPX_TEST_THROW(
                    completed.futures.back().get(), std::runtime_error);
        }
    }
}

int hpx_main(variables_map&)
{
    {
        test_wait_for_two_out_of_five_futures();
        test_wait_for_three_out_of_five_futures();
        test_wait_for_two_out_of_five_late_futures();
        test_wait_for_two_out_of_five_deferred_futures();
        test_wait_for_either_of_two_futures_list_1();
        test_wait_for_either_of_two_futures_list_2();
        test_wait_for_either_of_five_futures_1_from_list();
        test_wait_for_either_of_five_futures_1_from_list_iterators();
        test_when_some_indices_across_ranges();
        test_when_some_count_across_ranges();
        test_when_some_from_forward_list();
        test_when_some_concurrent_completion();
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
