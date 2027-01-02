//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// stable_sort used to leak its temporary buffer and the elements in it if the
// comparison function threw an exception.

#include <hpx/algorithm.hpp>
#include <hpx/exception.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <vector>

// counts the objects that are alive
struct counted
{
    static std::atomic<std::ptrdiff_t> alive;

    explicit counted(std::size_t v) noexcept
      : value(v)
    {
        ++alive;
    }
    counted(counted const& rhs) noexcept
      : value(rhs.value)
    {
        ++alive;
    }
    counted(counted&& rhs) noexcept
      : value(rhs.value)
    {
        ++alive;
    }
    counted& operator=(counted const&) = default;
    counted& operator=(counted&&) = default;
    ~counted()
    {
        --alive;
    }

    std::size_t value;
};

std::atomic<std::ptrdiff_t> counted::alive(0);

// returns whether the comparison function has thrown
template <typename Sort>
bool test_throw(std::size_t size, std::size_t throw_at, Sort&& sort)
{
    HPX_TEST_EQ(counted::alive.load(), std::ptrdiff_t(0));

    bool caught = false;
    {
        std::vector<counted> values;
        values.reserve(size);
        for (std::size_t i = 0; i != size; ++i)
        {
            values.emplace_back((i * 7919) % 10007);
        }

        std::atomic<std::size_t> count(0);
        try
        {
            sort(values, [&](counted const& lhs, counted const& rhs) {
                if (++count == throw_at)
                {
                    throw std::runtime_error("comparison failed");
                }
                return lhs.value < rhs.value;
            });
        }
        catch (hpx::exception_list const&)
        {
            caught = true;
        }
    }

    // the elements in the temporary buffer must be destroyed as well
    HPX_TEST_EQ(counted::alive.load(), std::ptrdiff_t(0));
    counted::alive = 0;

    return caught;
}

int hpx_main()
{
    auto sort = [](std::vector<counted>& values, auto comp) {
        hpx::stable_sort(values.begin(), values.end(), comp);
    };
    auto sort_seq = [](std::vector<counted>& values, auto comp) {
        hpx::stable_sort(
            hpx::execution::seq, values.begin(), values.end(), comp);
    };
    auto sort_par = [](std::vector<counted>& values, auto comp) {
        hpx::stable_sort(
            hpx::execution::par, values.begin(), values.end(), comp);
    };

    // The temporary buffer is used for more than 72 elements. The two sizes
    // move a different half of the elements to the buffer. Throw from every
    // single comparison.
    for (std::size_t size : {100, 200})
    {
        std::size_t throw_at = 1;
        while (test_throw(size, throw_at, sort))
        {
            ++throw_at;
        }
        HPX_TEST_LT(size, throw_at);

        HPX_TEST(test_throw(size, size, sort_seq));
        HPX_TEST(test_throw(size, size, sort_par));
    }

    // large enough to be sorted in parts by several threads, one of the
    // comparisons done while sorting the parts throws
    HPX_TEST(test_throw(200000, 10000, sort_par));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
