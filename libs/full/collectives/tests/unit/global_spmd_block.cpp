//  Copyright (c) 2017 Antoine Tran Tan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/testing.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <iterator>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

std::size_t images_per_locality = 7;
std::size_t iterations = 20;
std::size_t test_value = 4;
std::array<std::atomic<std::size_t>, 4> c;

struct explicit_image_id
{
    std::size_t value;

    explicit operator std::size_t() const& noexcept
    {
        return value;
    }

    explicit operator std::size_t() const&& = delete;
};

void bulk_test_function(hpx::lcos::spmd_block block, std::size_t arg)
{
    std::size_t num_images =
        hpx::get_num_localities(hpx::launch::sync) * images_per_locality;

    HPX_TEST_EQ(block.get_images_per_locality(), images_per_locality);
    HPX_TEST_EQ(block.get_num_images(), num_images);
    HPX_TEST_EQ(block.this_image() < num_images, true);
    HPX_TEST_EQ(arg, test_value * 10);

    for (std::size_t i = 0, test_count = images_per_locality; i < iterations;
        i++, test_count += images_per_locality)
    {
        ++c[0];
        block.sync_all();
        HPX_TEST_EQ(c[0], test_count);
        block.sync_all();
    }

    // Test sync_images() with individual values
    std::size_t image_id = block.this_image();
    std::size_t o =
        (block.this_image() / images_per_locality) * images_per_locality;

    if ((image_id == o + 0) || (image_id == o + 1))
    {
        ++c[1];
    }
    block.sync_images(o + 0, o + 1);
    if ((image_id == o + 0) || (image_id == o + 1))
    {
        HPX_TEST_EQ(c[1], (std::size_t) 2);
    }

    if ((image_id == o + 2) || (image_id == o + 3))
    {
        ++c[2];
    }
    auto variadic = block.sync_images(hpx::launch::async, o + 2, o + 3, o + 2);
    if (image_id != o + 2 && image_id != o + 3)
    {
        HPX_TEST(variadic.is_ready());
    }
    variadic.get();
    if ((image_id == o + 2) || (image_id == o + 3))
    {
        HPX_TEST_EQ(c[2], (std::size_t) 2);
    }

    // Test sync_images() with vector of values
    std::vector<std::size_t> vec_images = {o + 6, o + 4, o + 5, o + 4};

    if ((image_id == o + 4) || (image_id == o + 5) || (image_id == o + 6))
    {
        ++c[3];
    }
    block.sync_images(vec_images);
    if ((image_id == o + 4) || (image_id == o + 5) || (image_id == o + 6))
    {
        HPX_TEST_EQ(c[3], (std::size_t) 3);
    }
    block.sync_images(vec_images);
    if ((image_id == o + 4) || (image_id == o + 5) || (image_id == o + 6))
    {
        ++c[3];
    }
    block.sync_images(vec_images.begin(), vec_images.end());
    if ((image_id == o + 4) || (image_id == o + 5) || (image_id == o + 6))
    {
        HPX_TEST_EQ(c[3], (std::size_t) 6);
    }

    static std::array<std::atomic<std::size_t>, 4> arrivals{};
    auto check_async_subset = [image_id, o](std::size_t round, auto&& start) {
        bool const participates = image_id >= o + 4;
        if (participates)
        {
            ++arrivals[round];
        }
        auto sync = start();
        if (!participates)
        {
            HPX_TEST(sync.is_ready());
        }
        sync.get();
        if (participates)
        {
            HPX_TEST_EQ(arrivals[round].load(), std::size_t(3));
        }
    };
    for (std::size_t i = 0; i != 2; ++i)
    {
        check_async_subset(i,
            [&] { return block.sync_images(hpx::launch::async, vec_images); });
        block.sync_images(vec_images);
    }

    std::array<explicit_image_id, 4> const explicit_images{
        {{o + 6}, {o + 4}, {o + 5}, {o + 4}}};
    block.sync_images(explicit_images.begin(), explicit_images.end());
    check_async_subset(2, [&] {
        return block.sync_images(
            hpx::launch::async, explicit_images.begin(), explicit_images.end());
    });

    // Stream iterators share a cursor and cannot be scanned twice.
    using image_iterator = std::istream_iterator<std::size_t>;
    std::string const input = std::to_string(o + 6) + " " +
        std::to_string(o + 4) + " " + std::to_string(o + 5) + " " +
        std::to_string(o + 4);
    std::istringstream sync_input(input);
    block.sync_images(image_iterator(sync_input), image_iterator());
    std::istringstream async_input(input);
    check_async_subset(3, [&] {
        return block.sync_images(
            hpx::launch::async, image_iterator(async_input), image_iterator());
    });

    block.sync_images();
    auto empty_variadic = block.sync_images(hpx::launch::async);
    HPX_TEST(empty_variadic.is_ready());
    empty_variadic.get();

    std::vector<std::size_t> const empty;
    block.sync_images(empty);
    auto sync = block.sync_images(hpx::launch::async, empty);
    HPX_TEST(sync.is_ready());
    sync.get();
}
HPX_PLAIN_ACTION(bulk_test_function, bulk_test_action)

int main()
{
    std::size_t arg = test_value * 10;
    bulk_test_action act;

    // Initialize our atomics
    for (std::size_t i = 0; i < 4; i++)
    {
        c[i] = (std::size_t) 0;
    }

    hpx::future<void> join = hpx::lcos::define_spmd_block(
        "block1", images_per_locality, std::move(act), arg);

    join.get();

    return hpx::util::report_errors();
}
#endif
