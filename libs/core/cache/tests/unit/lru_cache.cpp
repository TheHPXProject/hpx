//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/cache.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <memory>
#include <utility>

using cache_type = hpx::util::cache::lru_cache<int, int>;

///////////////////////////////////////////////////////////////////////////////
void test_insert_evicts_least_recently_used()
{
    cache_type c(3);

    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST(c.insert(i, i));
    }
    HPX_TEST(!c.insert(0, 10));    // already in the cache

    // touch key 0, key 1 is the least recently used one now
    int value = -1;
    HPX_TEST(c.get_entry(0, value));
    HPX_TEST_EQ(value, 0);

    HPX_TEST(c.insert(3, 3));
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(3));
    HPX_TEST(c.holds_key(0));
    HPX_TEST(!c.holds_key(1));
    HPX_TEST(c.holds_key(2));
    HPX_TEST(c.holds_key(3));
}

///////////////////////////////////////////////////////////////////////////////
void test_erase_keeps_size()
{
    cache_type c(3);

    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST(c.insert(i, i));
    }

    // erasing an entry frees its space
    auto const is_key_1 = [](std::pair<int, int> const& p) {
        return p.first == 1;
    };
    HPX_TEST_EQ(c.erase(is_key_1), static_cast<std::size_t>(1));
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(2));

    // so the next insertion does not evict anything
    HPX_TEST(c.insert(3, 3));
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(3));
    HPX_TEST(c.holds_key(0));
    HPX_TEST(c.holds_key(2));
    HPX_TEST(c.holds_key(3));

    // erasing all entries, then shrinking the cache, leaves it empty
    auto const all = [](std::pair<int, int> const&) { return true; };
    HPX_TEST_EQ(c.erase(all), static_cast<std::size_t>(3));
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(0));
    c.reserve(1);
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(0));

    // the full capacity is available again
    c.reserve(3);
    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST(c.insert(i, i));
    }
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(3));
    HPX_TEST(c.holds_key(0));
    HPX_TEST(c.holds_key(1));
    HPX_TEST(c.holds_key(2));
}

///////////////////////////////////////////////////////////////////////////////
void test_unlimited_size()
{
    // a maximum size of zero means no size limitation
    cache_type c;
    HPX_TEST_EQ(c.capacity(), static_cast<std::size_t>(0));

    for (int i = 0; i != 100; ++i)
    {
        HPX_TEST(c.insert(i, i));
    }
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(100));

    // limiting the size evicts the least recently used entries
    c.reserve(10);
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(10));
    HPX_TEST(!c.holds_key(89));
    HPX_TEST(c.holds_key(90));
    HPX_TEST(c.holds_key(99));

    // removing the limit again does not evict anything
    c.reserve(0);
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(10));
    HPX_TEST(c.insert(100, 100));
    HPX_TEST_EQ(c.size(), static_cast<std::size_t>(11));
}

///////////////////////////////////////////////////////////////////////////////
void test_update_if()
{
    cache_type c(3);
    HPX_TEST(c.insert(0, 0));

    // the update goes ahead if the callable returns true
    HPX_TEST(c.update_if(0, 10, [](int, int) { return true; }));
    int value = -1;
    HPX_TEST(c.get_entry(0, value));
    HPX_TEST_EQ(value, 10);

    // the update does not succeed if the callable returns false
    HPX_TEST(!c.update_if(0, 20, [](int, int) { return false; }));
    HPX_TEST(c.get_entry(0, value));
    HPX_TEST_EQ(value, 10);

    // a missing entry is inserted without asking the callable
    HPX_TEST(c.update_if(1, 1, [](int, int) { return false; }));
    HPX_TEST(c.get_entry(1, value));
    HPX_TEST_EQ(value, 1);
}

///////////////////////////////////////////////////////////////////////////////
void test_get_entry()
{
    cache_type c(3);
    HPX_TEST(c.insert(5, 50));

    int key = -1;
    int value = -1;
    HPX_TEST(c.get_entry(5, key, value));
    HPX_TEST_EQ(key, 5);
    HPX_TEST_EQ(value, 50);

    value = -1;
    HPX_TEST(c.get_entry(5, value));
    HPX_TEST_EQ(value, 50);

    HPX_TEST(!c.get_entry(6, value));
}

///////////////////////////////////////////////////////////////////////////////
void test_copy_and_move()
{
    // copy construction and copy assignment rebind map_ iterators to the copy's
    // storage_ list and preserve LRU order
    {
        cache_type assigned(1);
        HPX_TEST(assigned.insert(99, 990));

        std::unique_ptr<cache_type> copy_ptr;
        {
            cache_type orig(3);
            HPX_TEST(orig.insert(1, 10));
            HPX_TEST(orig.insert(2, 20));
            HPX_TEST(orig.insert(3, 30));

            // touch key 1 so key 2 becomes least recently used
            int v = -1;
            HPX_TEST(orig.get_entry(1, v));
            HPX_TEST_EQ(v, 10);

            copy_ptr = std::make_unique<cache_type>(orig);
            assigned = orig;

            // touching and evicting in the copy must not splice or evict nodes
            // from orig
            HPX_TEST(copy_ptr->get_entry(2, v));
            copy_ptr->reserve(2);
            HPX_TEST_EQ(orig.size(), static_cast<std::size_t>(3));
            HPX_TEST(orig.holds_key(1));
            HPX_TEST(orig.holds_key(2));
            HPX_TEST(orig.holds_key(3));
        }

        // orig is now destroyed; copy_ptr and assigned must remain valid
        int val = -1;
        HPX_TEST(!copy_ptr->holds_key(3));
        HPX_TEST(copy_ptr->get_entry(1, val));
        HPX_TEST_EQ(val, 10);
        HPX_TEST(copy_ptr->get_entry(2, val));
        HPX_TEST_EQ(val, 20);
        copy_ptr.reset();

        // assigned preserved orig's LRU order (key 2 was LRU)
        assigned.reserve(2);
        HPX_TEST(!assigned.holds_key(2));
        HPX_TEST(assigned.get_entry(1, val));
        HPX_TEST_EQ(val, 10);
        HPX_TEST(assigned.get_entry(3, val));
        HPX_TEST_EQ(val, 30);
    }

    // move construction and move assignment reset the moved-from size so
    // reserve() does not evict from an empty list
    {
        cache_type src(3);
        HPX_TEST(src.insert(1, 10));
        HPX_TEST(src.insert(2, 20));

        cache_type moved(std::move(src));
        // NOLINTBEGIN(bugprone-use-after-move)
        HPX_TEST_EQ(src.size(), static_cast<std::size_t>(0));
        src.reserve(1);
        HPX_TEST(src.insert(7, 70));
        HPX_TEST_EQ(src.size(), static_cast<std::size_t>(1));
        // NOLINTEND(bugprone-use-after-move)

        int val = -1;
        HPX_TEST_EQ(moved.size(), static_cast<std::size_t>(2));
        HPX_TEST(moved.get_entry(1, val));
        HPX_TEST_EQ(val, 10);
        HPX_TEST(moved.get_entry(2, val));
        HPX_TEST_EQ(val, 20);

        cache_type move_assigned(1);
        HPX_TEST(move_assigned.insert(5, 50));
        move_assigned = std::move(moved);
        // NOLINTBEGIN(bugprone-use-after-move)
        HPX_TEST_EQ(moved.size(), static_cast<std::size_t>(0));
        moved.reserve(1);
        // NOLINTEND(bugprone-use-after-move)

        HPX_TEST_EQ(move_assigned.size(), static_cast<std::size_t>(2));
        HPX_TEST(move_assigned.get_entry(1, val));
        HPX_TEST_EQ(val, 10);
        HPX_TEST(move_assigned.get_entry(2, val));
        HPX_TEST_EQ(val, 20);
    }
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    test_insert_evicts_least_recently_used();
    test_erase_keeps_size();
    test_unlimited_size();
    test_update_if();
    test_get_entry();
    test_copy_and_move();

    return hpx::util::report_errors();
}
