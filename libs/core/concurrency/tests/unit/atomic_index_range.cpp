//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/optional.hpp>
#include <hpx/program_options.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <utility>
#include <vector>

using hpx::concurrency::detail::atomic_index_range;
using hpx::concurrency::detail::queue_end;

unsigned int seed = std::random_device{}();

// The range has no padding: many of them fit into one cache line.
static_assert(sizeof(atomic_index_range<>) == 2 * sizeof(std::uint32_t));
static_assert(
    sizeof(atomic_index_range<std::uint16_t>) == 2 * sizeof(std::uint16_t));

void test_basic()
{
    {
        atomic_index_range<> r;
        HPX_TEST(r.empty());
        HPX_TEST(!r.pop_left());
        HPX_TEST(!r.pop_right());
        HPX_TEST(!r.pop_left_chunk(1));
        HPX_TEST(!r.pop_right_chunk(1));
    }

    {
        // both ends meet in the middle
        atomic_index_range<> r(3, 8);
        HPX_TEST_EQ(*r.pop_left(), 3u);
        HPX_TEST_EQ(*r.pop_right(), 7u);
        HPX_TEST_EQ(*r.pop<queue_end::left>(), 4u);
        HPX_TEST_EQ(*r.pop<queue_end::right>(), 6u);
        HPX_TEST(r.get_current_range() == std::make_pair(5u, 6u));
        HPX_TEST_EQ(*r.pop_right(), 5u);
        HPX_TEST(r.empty());
        HPX_TEST(!r.pop_left());
    }

    {
        // a step takes every step-th item, from either end
        atomic_index_range<> r(10, 22);
        HPX_TEST_EQ(*r.pop_left(3), 10u);
        HPX_TEST_EQ(*r.pop_right(3), 19u);
        HPX_TEST_EQ(*r.pop_left(3), 13u);
        HPX_TEST_EQ(*r.pop_right(3), 16u);
        HPX_TEST(r.empty());
        HPX_TEST(!r.pop_left(3));
        HPX_TEST(!r.pop_right(3));
    }

    {
        // a chunk takes a fraction of the items left, at least one
        atomic_index_range<> r(0, 10);
        HPX_TEST(*r.pop_left_chunk(2) == std::make_pair(0u, 5u));
        HPX_TEST(*r.pop_right_chunk(2) == std::make_pair(8u, 10u));
        HPX_TEST(*r.pop_right_chunk(5) == std::make_pair(7u, 8u));

        // divisor one takes everything left
        HPX_TEST(*r.pop_left_chunk(1) == std::make_pair(5u, 7u));
        HPX_TEST(r.empty());
    }

    {
        // the length of a range of all values of a signed index type doesn't
        // fit into the type: chunks are still the given fraction
        constexpr std::int32_t min = (std::numeric_limits<std::int32_t>::min)();
        constexpr std::int32_t max = (std::numeric_limits<std::int32_t>::max)();
        constexpr std::int32_t half =
            static_cast<std::int32_t>((std::int64_t(max) - min) / 2);

        atomic_index_range<std::int32_t> r(min, max);
        HPX_TEST(*r.pop_left_chunk(2) == std::make_pair(min, min + half));
        HPX_TEST(*r.pop_right_chunk(1) == std::make_pair(min + half, max));
        HPX_TEST(r.empty());

        atomic_index_range<std::int32_t> all(min, max);
        HPX_TEST(*all.pop_left_chunk(1) == std::make_pair(min, max));
        HPX_TEST(all.empty());
    }

    {
        // copies are independent of the original
        atomic_index_range<> r(0, 4);
        HPX_TEST_EQ(*r.pop_left(), 0u);

        atomic_index_range<> copy(r);
        HPX_TEST_EQ(*copy.pop_left(), 1u);
        HPX_TEST_EQ(*r.pop_left(), 1u);

        atomic_index_range<> assigned;
        assigned = r;
        HPX_TEST(assigned.get_current_range() == std::make_pair(2u, 4u));

        r.reset(20, 21);
        HPX_TEST_EQ(*r.pop_right(), 20u);
        HPX_TEST(r.empty());
        HPX_TEST(assigned.get_current_range() == std::make_pair(2u, 4u));
    }
}

// Threads take items from an array of adjacent ranges, from both ends and
// with different steps per range: every item is taken exactly once.
void test_concurrent_array()
{
    constexpr std::uint32_t num_ranges = 64;
    constexpr std::uint32_t items_per_range = 6000;

    std::vector<atomic_index_range<>> ranges(num_ranges);
    std::vector<std::uint32_t> steps(num_ranges);
    for (std::uint32_t i = 0; i != num_ranges; ++i)
    {
        steps[i] = 1 + i % 4;
        ranges[i].reset(i * items_per_range, (i + 1) * items_per_range);
    }

    std::size_t const num_tasks = 2 * hpx::get_num_worker_threads();
    std::vector<std::vector<std::uint32_t>> taken(num_tasks);

    std::vector<hpx::future<void>> fs;
    fs.reserve(num_tasks);
    for (std::size_t t = 0; t != num_tasks; ++t)
    {
        fs.push_back(hpx::async([&, t]() {
            std::mt19937 gen(static_cast<unsigned int>(seed + t));
            std::uniform_int_distribution<std::uint32_t> pick(
                0, num_ranges - 1);
            std::uniform_int_distribution<int> side(0, 1);

            auto const all_empty = [&]() {
                return std::all_of(ranges.begin(), ranges.end(),
                    [](auto const& r) { return r.empty(); });
            };

            while (true)
            {
                std::uint32_t const i = pick(gen);
                auto const item = side(gen) == 0 ?
                    ranges[i].pop_left(steps[i]) :
                    ranges[i].pop_right(steps[i]);
                if (item)
                {
                    taken[t].push_back(*item);
                }
                else if (all_empty())
                {
                    break;
                }
            }
        }));
    }
    hpx::wait_all(fs);

    std::vector<std::uint32_t> all;
    for (auto const& v : taken)
    {
        all.insert(all.end(), v.begin(), v.end());
    }
    std::sort(all.begin(), all.end());

    std::vector<std::uint32_t> expected;
    for (std::uint32_t i = 0; i != num_ranges; ++i)
    {
        HPX_TEST(ranges[i].empty());
        for (std::uint32_t item = i * items_per_range;
            item < (i + 1) * items_per_range; item += steps[i])
        {
            expected.push_back(item);
        }
    }
    HPX_TEST(all == expected);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
    {
        seed = vm["seed"].as<unsigned int>();
    }
    std::cout << "Using seed: " << seed << '\n';

    test_basic();
    test_concurrent_array();

    return hpx::local::finalize();
}

int main(int argc, char** argv)
{
    hpx::local::init_params i;
    hpx::program_options::options_description desc_cmdline(
        "usage: " HPX_APPLICATION_STRING " [options]");
    desc_cmdline.add_options()("seed,s",
        hpx::program_options::value<unsigned int>(),
        "the random number generator seed to use for this run");
    i.desc_cmdline = desc_cmdline;
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, i), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
