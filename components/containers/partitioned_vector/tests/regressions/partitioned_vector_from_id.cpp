//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Constructing a partitioned_vector from a future id returned before the vector
// was initialized, ignored all errors, and accessed the new object later on,
// even if it had been moved or destroyed.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <exception>
#include <stdexcept>
#include <utility>

// partitioned_vector<int> is predefined in the partitioned_vector module
#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

void test_construct_from_id(hpx::id_type const& id, std::size_t size)
{
    // the id becomes available only after the constructor was called
    hpx::future<hpx::id_type> f = hpx::async([id] {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
        return id;
    });

    hpx::partitioned_vector<int> v(std::move(f));
    HPX_TEST_EQ(v.size(), size);

    hpx::partitioned_vector<int> const moved(std::move(v));
    HPX_TEST_EQ(moved.size(), size);
    if (moved.size() == size)
    {
        for (std::size_t i = 0; i != size; ++i)
        {
            HPX_TEST_EQ(
                moved.get_value(hpx::launch::sync, i), static_cast<int>(i));
        }
    }
}

void test_construct_from_exceptional_id()
{
    bool caught_exception = false;
    try
    {
        hpx::partitioned_vector<int> const v(
            hpx::make_exceptional_future<hpx::id_type>(
                std::make_exception_ptr(std::runtime_error("no id"))));
        HPX_TEST(false);
    }
    catch (std::runtime_error const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

int hpx_main()
{
    constexpr std::size_t size = 20;

    hpx::partitioned_vector<int> v(
        size, hpx::container_layout(4, hpx::find_all_localities()));
    for (std::size_t i = 0; i != size; ++i)
    {
        v.set_value(hpx::launch::sync, i, static_cast<int>(i));
    }
    v.register_as(hpx::launch::sync, "partitioned_vector_from_id");

    test_construct_from_id(v.get_id(), size);
    test_construct_from_exceptional_id();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
