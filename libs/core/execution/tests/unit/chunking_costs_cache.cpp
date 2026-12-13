//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The cache of the costs of an executor keeps them for a key until one of the
// values they come from changes, and its readers never see costs mixed from
// two stores.

#include <hpx/modules/execution.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
namespace ex = hpx::execution::experimental;

namespace {

    // a new generation of the values the costs come from
    void new_generation()
    {
        ex::detail::set_continuation_cost(ex::detail::get_continuation_cost());
    }

    void test_cached_by_key_and_generation()
    {
        ex::detail::chunking_costs_cache const cache;
        int computed = 0;
        auto const compute = [&] {
            ++computed;
            return ex::chunking_costs{1us, 2ns, 3ns, 4ns};
        };

        auto const costs = cache.get(1, compute);
        HPX_TEST(costs.min_chunk_time == 1us && costs.core_cost == 2ns &&
            costs.start_cost == 3ns && costs.continuation_cost == 4ns);
        HPX_TEST_EQ(computed, 1);

        // cached for the same key
        auto const cached = cache.get(1, compute);
        HPX_TEST(cached.min_chunk_time == 1us && cached.core_cost == 2ns &&
            cached.start_cost == 3ns && cached.continuation_cost == 4ns);
        HPX_TEST_EQ(computed, 1);

        // computed again for another key, then cached for it
        cache.get(2, compute);
        HPX_TEST_EQ(computed, 2);
        cache.get(2, compute);
        HPX_TEST_EQ(computed, 2);

        // computed again once a value they come from changed
        std::uint64_t const generation =
            ex::detail::get_chunking_costs_generation();
        new_generation();
        HPX_TEST_NEQ(ex::detail::get_chunking_costs_generation(), generation);
        cache.get(2, compute);
        HPX_TEST_EQ(computed, 3);
        cache.get(2, compute);
        HPX_TEST_EQ(computed, 3);
    }

    // the costs of a key, all four from it, so that a mixed read shows
    ex::chunking_costs costs_of(std::uint64_t const key)
    {
        auto const n = std::chrono::nanoseconds(static_cast<long long>(key));
        return ex::chunking_costs{n, n, n, n};
    }

    void test_concurrent_readers()
    {
        ex::detail::chunking_costs_cache const cache;
        std::atomic<bool> stop(false);
        std::atomic<std::size_t> mixed(0);

        auto const reader = [&](std::uint64_t const first) {
            std::uint64_t key = first;
            while (!stop.load(std::memory_order_relaxed))
            {
                ex::chunking_costs const c =
                    cache.get(key, [key] { return costs_of(key); });
                auto const n =
                    std::chrono::nanoseconds(static_cast<long long>(key));
                if (c.min_chunk_time != n || c.core_cost != n ||
                    c.start_cost != n || c.continuation_cost != n)
                {
                    mixed.fetch_add(1, std::memory_order_relaxed);
                }
                key = key % 7 + 1;
            }
        };

        std::vector<std::thread> threads;
        for (std::uint64_t i = 1; i != 5; ++i)
            threads.emplace_back(reader, i);

        // change the generation meanwhile
        auto const until = std::chrono::steady_clock::now() + 200ms;
        while (std::chrono::steady_clock::now() < until)
        {
            new_generation();
            std::this_thread::yield();
        }
        stop.store(true);
        for (std::thread& t : threads)
            t.join();

        HPX_TEST_EQ(mixed.load(), static_cast<std::size_t>(0));
    }

    void test_pool_keys()
    {
        using key = ex::detail::pool_chunking_costs_key;
        std::size_t const max = static_cast<std::size_t>(key::field_max);
        std::size_t const tag_max = static_cast<std::size_t>(key::pool_tag_max);

        // each field in its own bits
        auto const k = key::make(1, true, 2, 3, 4);
        HPX_TEST(k.has_value());
        HPX_TEST(k != key::make(0, true, 2, 3, 4));
        HPX_TEST(k != key::make(1, false, 2, 3, 4));
        HPX_TEST(k != key::make(1, true, 3, 2, 4));
        HPX_TEST(k != key::make(1, true, 2, 4, 3));
        HPX_TEST(key::make(tag_max, true, max, max, max).has_value());
        HPX_TEST(key::make(tag_max, true, max, max, max) !=
            key::make(tag_max, true, max, max, max - 1));

        // none if a field doesn't fit
        HPX_TEST(!key::make(0, false, 0, 0, max + 1).has_value());
        HPX_TEST(!key::make(0, true, max + 1, 0, 1).has_value());
        HPX_TEST(!key::make(0, true, 0, max + 1, 1).has_value());
        HPX_TEST(!key::make(tag_max + 1, false, 0, 0, 1).has_value());
    }

    void test_pool_costs()
    {
        int computed = 0;
        auto const compute = [&] {
            ++computed;
            return ex::chunking_costs{1us, 2ns, 3ns, 4ns};
        };
        new_generation();

        // cached by pool and cores; first core and active threads count
        // only with compositions
        std::size_t const pool = 3;
        ex::detail::get_pool_chunking_costs(pool, 2, false, 0, 0, compute);
        HPX_TEST_EQ(computed, 1);
        ex::detail::get_pool_chunking_costs(pool, 2, false, 5, 7, compute);
        HPX_TEST_EQ(computed, 1);
        ex::detail::get_pool_chunking_costs(pool, 2, true, 5, 7, compute);
        HPX_TEST_EQ(computed, 2);
        ex::detail::get_pool_chunking_costs(pool, 2, true, 5, 7, compute);
        HPX_TEST_EQ(computed, 2);

        // a pool sharing the cache doesn't get them
        ex::detail::get_pool_chunking_costs(
            pool + ex::detail::num_pool_chunking_costs_caches, 2, true, 5, 7,
            compute);
        HPX_TEST_EQ(computed, 3);

        // costs whose key doesn't fit are computed every time
        std::size_t const too_many = static_cast<std::size_t>(
            ex::detail::pool_chunking_costs_key::field_max + 1);
        ex::detail::get_pool_chunking_costs(
            pool, too_many, false, 0, 0, compute);
        ex::detail::get_pool_chunking_costs(
            pool, too_many, false, 0, 0, compute);
        HPX_TEST_EQ(computed, 5);
    }

    void test_incomplete_lookups()
    {
        ex::detail::chunking_costs_cache const cache;
        int computed = 0;
        bool complete = false;
        auto const compute = [&] {
            ++computed;
            return ex::detail::chunking_costs_lookup{
                ex::chunking_costs{1us, 2ns, 3ns, 4ns}, complete};
        };

        // incomplete costs (a lookup that failed) are returned, not cached
        auto const costs = cache.get(1, compute);
        HPX_TEST(costs.min_chunk_time == 1us && costs.core_cost == 2ns &&
            costs.start_cost == 3ns && costs.continuation_cost == 4ns);
        cache.get(1, compute);
        HPX_TEST_EQ(computed, 2);

        // complete ones are
        complete = true;
        cache.get(1, compute);
        HPX_TEST_EQ(computed, 3);
        cache.get(1, compute);
        HPX_TEST_EQ(computed, 3);

        // likewise in the caches of the pools, and returned when their key
        // doesn't fit
        new_generation();
        complete = false;
        std::size_t const pool = 4;
        ex::detail::get_pool_chunking_costs(pool, 2, false, 0, 0, compute);
        ex::detail::get_pool_chunking_costs(pool, 2, false, 0, 0, compute);
        HPX_TEST_EQ(computed, 5);
        complete = true;
        ex::detail::get_pool_chunking_costs(pool, 2, false, 0, 0, compute);
        ex::detail::get_pool_chunking_costs(pool, 2, false, 0, 0, compute);
        HPX_TEST_EQ(computed, 6);

        std::size_t const too_many = static_cast<std::size_t>(
            ex::detail::pool_chunking_costs_key::field_max + 1);
        auto const unfit = ex::detail::get_pool_chunking_costs(
            pool, too_many, false, 0, 0, compute);
        HPX_TEST(unfit.min_chunk_time == 1us && unfit.core_cost == 2ns &&
            unfit.start_cost == 3ns && unfit.continuation_cost == 4ns);
        HPX_TEST_EQ(computed, 7);
    }

    void test_pool_caches()
    {
        // pools whose index differs by a multiple of the number of caches
        // share one
        std::size_t const n = ex::detail::num_pool_chunking_costs_caches;
        HPX_TEST_EQ(&ex::detail::get_pool_chunking_costs_cache(1),
            &ex::detail::get_pool_chunking_costs_cache(1 + n));
        HPX_TEST_NEQ(&ex::detail::get_pool_chunking_costs_cache(0),
            &ex::detail::get_pool_chunking_costs_cache(1));
    }
}    // namespace

int main()
{
    test_cached_by_key_and_generation();
    test_concurrent_readers();
    test_pool_keys();
    test_pool_costs();
    test_incomplete_lookups();
    test_pool_caches();

    return hpx::util::report_errors();
}
