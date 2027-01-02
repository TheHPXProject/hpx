//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parallel stable_sort used to move-assign to the elements of its temporary
// buffer without constructing them first, which crashed for types like
// std::string.

#include <hpx/algorithm.hpp>
#include <hpx/exception.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

std::atomic<std::size_t> live_objects(0);
std::atomic<std::size_t> dead_assignments(0);

// knows whether it was constructed
struct tracked
{
    explicit tracked(int v) noexcept
      : value(v)
      , self(this)
    {
        ++live_objects;
    }

    tracked(tracked&& rhs) noexcept
      : value(rhs.value)
      , self(this)
    {
        ++live_objects;
    }

    tracked& operator=(tracked&& rhs) noexcept
    {
        if (self != this)
        {
            ++dead_assignments;
        }
        value = rhs.value;
        return *this;
    }

    ~tracked()
    {
        self = nullptr;
        --live_objects;
    }

    friend bool operator<(tracked const& lhs, tracked const& rhs) noexcept
    {
        return lhs.value < rhs.value;
    }

    int value;
    tracked* volatile self;
};

// the destructor doesn't throw, but it isn't noexcept
struct potentially_throwing_destructor : tracked
{
    using tracked::tracked;

    potentially_throwing_destructor(
        potentially_throwing_destructor&&) = default;
    potentially_throwing_destructor& operator=(
        potentially_throwing_destructor&&) = default;

    ~potentially_throwing_destructor() noexcept(false) {}
};

int value_at(std::size_t i)
{
    return static_cast<int>((i * 7919) % 10007);
}

template <typename T>
void test_tracked(std::size_t size)
{
    dead_assignments = 0;
    {
        std::vector<T> values;
        values.reserve(size);
        for (std::size_t i = 0; i != size; ++i)
        {
            values.emplace_back(value_at(i));
        }

        hpx::stable_sort(hpx::execution::par, values.begin(), values.end());

        HPX_TEST(std::is_sorted(values.begin(), values.end()));
        HPX_TEST_EQ(live_objects.load(), size);
    }
    HPX_TEST_EQ(live_objects.load(), std::size_t(0));
    HPX_TEST_EQ(dead_assignments.load(), std::size_t(0));
}

void test_string(std::size_t size)
{
    std::vector<std::string> values;
    values.reserve(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        values.push_back("too long for the small string optimization " +
            std::to_string(value_at(i)));
    }

    hpx::stable_sort(hpx::execution::par, values.begin(), values.end());
    HPX_TEST(std::is_sorted(values.begin(), values.end()));
}

// If moving an element to the buffer throws, the elements that are in the buffer
// already must be destroyed.
std::atomic<int> moves_until_throw(0);

struct throwing_move : tracked
{
    using tracked::tracked;

    throwing_move(throwing_move&& rhs)
      : tracked(static_cast<tracked&&>(rhs))
    {
        if (moves_until_throw.fetch_sub(1) == 1)
        {
            throw std::runtime_error("move failed");
        }
    }

    throwing_move& operator=(throwing_move&& rhs) = default;
};

template <typename ExPolicy>
void test_throwing_move(ExPolicy&& policy)
{
    // Both halves are sorted, so that the elements are moved to the buffer only
    // to merge the halves.
    int const half = 50000;
    int const size = 2 * half;
    std::vector<throwing_move> values;
    values.reserve(size);
    for (int i = 0; i != size; ++i)
    {
        values.emplace_back(i < half ? i + half : i - half);
    }

    bool caught = false;
    moves_until_throw = 10;
    try
    {
        hpx::stable_sort(policy, values.begin(), values.end());
    }
    catch (hpx::exception_list const&)
    {
        caught = true;
    }
    moves_until_throw = 0;

    HPX_TEST(caught);
    HPX_TEST_EQ(live_objects.load(), values.size());
}

int hpx_main()
{
    // Each half of the smaller size is sorted sequentially, without using the
    // buffer. For the larger sizes the buffer is used for this as well. With an
    // odd size the second half is smaller than the buffer.
    for (std::size_t size : {100000, 200000, 200001})
    {
        test_tracked<tracked>(size);
        test_tracked<potentially_throwing_destructor>(size);
        test_string(size);
    }

    test_throwing_move(hpx::execution::seq);
    test_throwing_move(hpx::execution::par);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
