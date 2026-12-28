//  Copyright (c) 2008-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/cache.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <memory_resource>
#include <string>
#include <utility>

///////////////////////////////////////////////////////////////////////////////
struct data
{
    constexpr data(char const* const k, char const* const v) noexcept
      : key(k)
      , value(v)
    {
    }

    char const* const key;
    char const* const value;
};

data cache_entries[] = {data("white", "255,255,255"),
    data("yellow", "255,255,0"), data("green", "0,255,0"),
    data("blue", "0,0,255"), data("magenta", "255,0,255"),
    data("black", "0,0,0"), data(nullptr, nullptr)};

///////////////////////////////////////////////////////////////////////////////
void test_lru_insert()
{
    using entry_type = hpx::util::cache::entries::lru_entry<std::string>;
    using cache_type = hpx::util::cache::local_cache<std::string, entry_type>;

    cache_type c(3);

    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.capacity());

    // insert all items into the cache
    for (data const* d = &cache_entries[0]; d->key != nullptr; ++d)
    {
        HPX_TEST(c.insert(d->key, d->value));
        HPX_TEST_LTE(c.size(), static_cast<cache_type::size_type>(3));
    }

    // there should be 3 items in the cache
    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());
}

///////////////////////////////////////////////////////////////////////////////
void test_lru_insert_with_touch()
{
    using entry_type = hpx::util::cache::entries::lru_entry<std::string>;
    using cache_type = hpx::util::cache::local_cache<std::string, entry_type>;

    cache_type c(3);

    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.capacity());

    // insert 3 items into the cache
    int i = 0;
    data* d = &cache_entries[0];

    for (/**/; i < 3 && d->key != nullptr; ++d, ++i)
    {
        HPX_TEST(c.insert(d->key, d->value));
        HPX_TEST_LTE(c.size(), static_cast<cache_type::size_type>(3));
    }

    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());

    // now touch the first item
    std::string white;
    HPX_TEST(c.get_entry("white", white));
    HPX_TEST_EQ(white, "255,255,255");

    // add two more items
    for (i = 0; i < 2 && d->key != nullptr; ++d, ++i)
    {
        HPX_TEST(c.insert(d->key, d->value));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());
    }

    // there should be 3 items in the cache, and white should be there as well
    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());
    HPX_TEST(c.holds_key("white"));
}

///////////////////////////////////////////////////////////////////////////////
void test_lru_clear()
{
    using entry_type = hpx::util::cache::entries::lru_entry<std::string>;
    using cache_type = hpx::util::cache::local_cache<std::string, entry_type>;

    cache_type c(3);

    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.capacity());

    // insert all items into the cache
    for (data const* d = &cache_entries[0]; d->key != nullptr; ++d)
    {
        HPX_TEST(c.insert(d->key, d->value));
        HPX_TEST_LTE(c.size(), static_cast<cache_type::size_type>(3));
    }

    c.clear();

    // there should be no items in the cache
    HPX_TEST_EQ(static_cast<cache_type::size_type>(0), c.size());
}

///////////////////////////////////////////////////////////////////////////////
struct erase_func
{
    explicit erase_func(std::string const& key)
      : key_(key)
    {
    }

    template <typename Entry>
    bool operator()(Entry const& e) const
    {
        return key_ == e.first;
    }

    std::string key_;
};

void test_lru_erase_one()
{
    using entry_type = hpx::util::cache::entries::lru_entry<std::string>;
    using cache_type = hpx::util::cache::local_cache<std::string, entry_type>;

    cache_type c(3);

    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.capacity());

    // insert all items into the cache
    for (data const* d = &cache_entries[0]; d->key != nullptr; ++d)
    {
        HPX_TEST(c.insert(d->key, d->value));
        HPX_TEST_LTE(c.size(), static_cast<cache_type::size_type>(3));
    }

    entry_type blue;
    HPX_TEST(c.get_entry("blue", blue));

    c.erase(erase_func("blue"));

    // there should be 2 items in the cache
    HPX_TEST(!c.get_entry("blue", blue));
    HPX_TEST_EQ(static_cast<cache_type::size_type>(2), c.size());
}

///////////////////////////////////////////////////////////////////////////////
void test_lru_update()
{
    using entry_type = hpx::util::cache::entries::lru_entry<std::string>;
    using cache_type = hpx::util::cache::local_cache<std::string, entry_type>;

    cache_type c(4);    // this time we can hold 4 items

    HPX_TEST_EQ(static_cast<cache_type::size_type>(4), c.capacity());

    // insert 3 items into the cache
    int i = 0;
    data* d = &cache_entries[0];

    for (/**/; i < 3 && d->key != nullptr; ++d, ++i)
    {
        HPX_TEST(c.insert(d->key, d->value));
        HPX_TEST_LTE(c.size(), static_cast<cache_type::size_type>(3));
    }

    // there should be 3 items in the cache
    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());

    // now update some items
    HPX_TEST(c.update("black", "255,0,0"));    // isn't in the cache
    HPX_TEST_EQ(static_cast<cache_type::size_type>(4), c.size());

    HPX_TEST(c.update("yellow", "255,0,0"));
    HPX_TEST_EQ(static_cast<cache_type::size_type>(4), c.size());

    std::string yellow;
    HPX_TEST(c.get_entry("yellow", yellow));
    HPX_TEST_EQ(yellow, "255,0,0");
}

///////////////////////////////////////////////////////////////////////////////
void test_lru_reserve()
{
    using entry_type = hpx::util::cache::entries::lru_entry<std::string>;
    using cache_type = hpx::util::cache::local_cache<std::string, entry_type>;

    {
        cache_type c(10);    // this time we can hold 10 items

        HPX_TEST_EQ(static_cast<cache_type::size_type>(10), c.capacity());

        // insert 3 items into the cache
        int i = 0;
        data* d = &cache_entries[0];
        for (/**/; i < 3 && d->key != nullptr; ++d, ++i)
        {
            HPX_TEST(c.insert(d->key, d->value));
            HPX_TEST_LTE(c.size(), static_cast<cache_type::size_type>(3));
        }

        // there should be 3 items in the cache
        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());

        // shrink the capacity but not below number of entries in the cache
        HPX_TEST(c.reserve(5));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(5), c.capacity());

        // nothing needed to be evicted
        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());
        HPX_TEST(c.holds_key("white"));
        HPX_TEST(c.holds_key("yellow"));
        HPX_TEST(c.holds_key("green"));
    }

    {
        cache_type c(10);

        HPX_TEST_EQ(static_cast<cache_type::size_type>(10), c.capacity());
        HPX_TEST_EQ(static_cast<cache_type::size_type>(0), c.size());

        // shrinking an empty cache must succeed
        HPX_TEST(c.reserve(5));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(5), c.capacity());
        HPX_TEST_EQ(static_cast<cache_type::size_type>(0), c.size());
    }

    {
        cache_type c(0);    // 0 means: no limit

        HPX_TEST_EQ(static_cast<cache_type::size_type>(0), c.capacity());

        // insert 5 items into the cache
        int i = 0;
        data* d = &cache_entries[0];
        for (/**/; i < 5 && d->key != nullptr; ++d, ++i)
        {
            HPX_TEST(c.insert(d->key, d->value));
            HPX_TEST_LTE(c.size(), static_cast<cache_type::size_type>(5));
        }

        // there should be 5 items in the cache
        HPX_TEST_EQ(static_cast<cache_type::size_type>(5), c.size());

        HPX_TEST(c.reserve(2));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(2), c.capacity());
        HPX_TEST_EQ(static_cast<cache_type::size_type>(2), c.size());
    }

    {
        cache_type c(5);

        HPX_TEST_EQ(static_cast<cache_type::size_type>(5), c.capacity());

        // insert 3 items into the cache
        int i = 0;
        data* d = &cache_entries[0];
        for (/**/; i < 3 && d->key != nullptr; ++d, ++i)
        {
            HPX_TEST(c.insert(d->key, d->value));
            HPX_TEST_LTE(c.size(), static_cast<cache_type::size_type>(5));
        }

        // there should be 3 items in the cache
        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());

        // reserve(0) removes the limit, it must not evict anything
        HPX_TEST(c.reserve(0));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(0), c.capacity());
        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_lru_free_space_order()
{
    using entry_type = hpx::util::cache::entries::lru_entry<int>;
    using cache_type = hpx::util::cache::local_cache<int, entry_type>;

    // shrinking evicts the least recently used entries, in order
    {
        cache_type c(5);

        // keys 0..4, 0 is the least recently used
        for (int i = 0; i != 5; ++i)
        {
            HPX_TEST(c.insert(i, i));
        }
        HPX_TEST_EQ(static_cast<cache_type::size_type>(5), c.size());

        // shrink the cache to 2 entries and check the return value
        HPX_TEST(c.reserve(2));
        // check that the size is 2
        HPX_TEST_EQ(static_cast<cache_type::size_type>(2), c.size());
        // check that keys 3 and 4 are still present
        HPX_TEST(c.holds_key(3));
        HPX_TEST(c.holds_key(4));
        // check that keys 0, 1 and 2 are gone
        HPX_TEST(!c.holds_key(0));
        HPX_TEST(!c.holds_key(1));
        HPX_TEST(!c.holds_key(2));
    }

    // an entry that was touched recently survives
    {
        cache_type c(5);

        for (int i = 0; i != 5; ++i)
        {
            HPX_TEST(c.insert(i, i));
        }

        // touch key 0 (see test_lru_insert_with_touch)
        int value = 0;
        HPX_TEST(c.get_entry(0, value));
        // shrink the cache to 2 entries
        HPX_TEST(c.reserve(2));
        // 0 was touched last and 4 inserted last, so they are the most recently
        // used ones and survive
        HPX_TEST_EQ(static_cast<cache_type::size_type>(2), c.size());
        HPX_TEST(c.holds_key(0));
        HPX_TEST(c.holds_key(4));
        HPX_TEST(!c.holds_key(1));
        HPX_TEST(!c.holds_key(2));
        HPX_TEST(!c.holds_key(3));
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_lru_insert_oversize_entry()
{
    using entry_type = hpx::util::cache::entries::size_entry<int>;
    using cache_type = hpx::util::cache::local_cache<int, entry_type>;

    cache_type c(3);

    // insert key 0 with an entry of size 1 and check that it succeeds
    HPX_TEST(c.insert(0, entry_type(0, 1)));

    // an entry larger than the whole cache can never fit: this used to
    // dereference an invalid iterator
    // insert key 1 with an entry of size 5 and check that it fails
    HPX_TEST(!c.insert(1, entry_type(1, 5)));
    // the rejected entry does not evict the other entries
    HPX_TEST_EQ(static_cast<cache_type::size_type>(1), c.size());
    HPX_TEST(c.holds_key(0));
}

///////////////////////////////////////////////////////////////////////////////
void test_lru_insert_existing_key()
{
    using entry_type = hpx::util::cache::entries::lru_entry<int>;
    using cache_type = hpx::util::cache::local_cache<int, entry_type>;

    cache_type c(3);

    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST(c.insert(i, i));
    }

    // inserting an existing key into a full cache fails without evicting
    // another entry first
    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST(!c.insert(i, i + 10));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());
        HPX_TEST(c.holds_key(0));
        HPX_TEST(c.holds_key(1));
        HPX_TEST(c.holds_key(2));
    }

    // the existing values are unchanged
    for (int i = 0; i != 3; ++i)
    {
        int value = -1;
        HPX_TEST(c.get_entry(i, value));
        HPX_TEST_EQ(i, value);
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_update_entry_size()
{
    using entry_type = hpx::util::cache::entries::size_entry<int>;
    using cache_type = hpx::util::cache::local_cache<int, entry_type>;

    // replacing an entry accounts for the size of the new entry
    {
        cache_type c(10);

        HPX_TEST(c.insert(0, entry_type(0, 1)));
        HPX_TEST(c.insert(1, entry_type(1, 2)));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());

        // grow key 0 from size 1 to size 4
        HPX_TEST(c.update(0, entry_type(10, 4)));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(6), c.size());

        // shrink key 1 from size 2 to size 1
        HPX_TEST(c.update(1, entry_type(11, 1)));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(5), c.size());

        // erasing everything brings the size back to zero, this used to
        // underflow and make every following insert fail
        c.erase();
        HPX_TEST_EQ(static_cast<cache_type::size_type>(0), c.size());
        HPX_TEST(c.insert(2, entry_type(2, 1)));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(1), c.size());
    }

    // growing an entry beyond the capacity evicts other entries
    {
        cache_type c(3);

        HPX_TEST(c.insert(0, entry_type(0, 1)));
        HPX_TEST(c.insert(1, entry_type(1, 1)));
        HPX_TEST(c.insert(2, entry_type(2, 1)));

        // grow key 0 to size 2, one of the other entries has to go
        HPX_TEST(c.update(0, entry_type(10, 2)));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());
        HPX_TEST(c.holds_key(0));
        HPX_TEST(c.holds_key(1) != c.holds_key(2));

        int value = 0;
        HPX_TEST(c.get_entry(0, value));
        HPX_TEST_EQ(10, value);
    }

    // an entry larger than the whole cache is rejected and the old entry is
    // kept
    {
        cache_type c(3);

        HPX_TEST(c.insert(0, entry_type(0, 1)));
        HPX_TEST(!c.update(0, entry_type(10, 5)));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(1), c.size());

        int value = -1;
        HPX_TEST(c.get_entry(0, value));
        HPX_TEST_EQ(0, value);
    }

    // the updated entry is not evicted to make room for itself, even if it
    // becomes the first candidate for eviction
    {
        cache_type c(5);

        HPX_TEST(c.insert(0, entry_type(0, 1)));
        HPX_TEST(c.insert(1, entry_type(1, 2)));

        // size_entry evicts bigger entries first, key 0 becomes the biggest
        // entry with the update, so only key 1 can make room
        HPX_TEST(c.update(0, entry_type(10, 4)));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(4), c.size());
        HPX_TEST(c.holds_key(0));
        HPX_TEST(!c.holds_key(1));

        int value = 0;
        HPX_TEST(c.get_entry(0, value));
        HPX_TEST_EQ(10, value);
    }
}

///////////////////////////////////////////////////////////////////////////////
// an entry which can refuse to be removed from the cache
struct pinned_entry : hpx::util::cache::entries::size_entry<int>
{
    pinned_entry() = default;

    pinned_entry(int value, std::size_t size, bool removable = true)
      : hpx::util::cache::entries::size_entry<int>(value, size)
      , removable_(removable)
    {
    }

    [[nodiscard]] bool remove() const noexcept
    {
        return removable_;
    }

    bool removable_ = true;
};

void test_update_entry_size_no_room()
{
    using cache_type = hpx::util::cache::local_cache<int, pinned_entry>;

    // if the other entries can't make room, the update fails and the old
    // entry is kept
    cache_type c(3);

    HPX_TEST(c.insert(0, pinned_entry(0, 1)));
    HPX_TEST(c.insert(1, pinned_entry(1, 2, false)));

    HPX_TEST(!c.update(0, pinned_entry(10, 2)));
    HPX_TEST_EQ(static_cast<cache_type::size_type>(3), c.size());
    HPX_TEST(c.holds_key(1));

    int value = -1;
    HPX_TEST(c.get_entry(0, value));
    HPX_TEST_EQ(0, value);
}

///////////////////////////////////////////////////////////////////////////////
// sizes to free beyond 2 GiB, which don't fit into a 32-bit long (as on 64-bit
// Windows)
void test_lru_free_large_sizes()
{
    using entry_type = hpx::util::cache::entries::size_entry<int>;
    using cache_type = hpx::util::cache::local_cache<int, entry_type>;

    if constexpr (sizeof(std::size_t) >= 8)
    {
        constexpr std::size_t gib = std::size_t(1) << 30;

        // insert has to free 2 GiB
        {
            cache_type c(4 * gib);

            HPX_TEST(c.insert(0, entry_type(0, 3 * gib)));
            HPX_TEST(c.insert(1, entry_type(1, 3 * gib)));
            HPX_TEST_EQ(3 * gib, c.size());
            HPX_TEST(!c.holds_key(0));
            HPX_TEST(c.holds_key(1));
        }

        // update has to free 2 GiB
        {
            cache_type c(4 * gib);

            HPX_TEST(c.insert(0, entry_type(0, 3 * gib)));
            HPX_TEST(c.insert(1, entry_type(1, gib)));
            HPX_TEST(c.update(1, entry_type(11, 3 * gib)));
            HPX_TEST_EQ(3 * gib, c.size());
            HPX_TEST(!c.holds_key(0));
            HPX_TEST(c.holds_key(1));
        }

        // reserve has to free 3 GiB, which takes both entries whichever is
        // evicted first
        {
            cache_type c(4 * gib);

            HPX_TEST(c.insert(0, entry_type(0, 2 * gib)));
            HPX_TEST(c.insert(1, entry_type(1, 2 * gib)));
            HPX_TEST(c.reserve(gib));
            HPX_TEST_EQ(static_cast<cache_type::size_type>(0), c.size());
        }
    }
}

///////////////////////////////////////////////////////////////////////////////
// the entry types discard first the entries their documentation names
void test_entry_eviction_order()
{
    // size_entry discards the biggest entries first
    {
        using entry_type = hpx::util::cache::entries::size_entry<int>;
        using cache_type = hpx::util::cache::local_cache<int, entry_type>;

        cache_type c(10);

        HPX_TEST(c.insert(0, entry_type(0, 2)));
        HPX_TEST(c.insert(1, entry_type(1, 5)));
        HPX_TEST(c.insert(2, entry_type(2, 3)));

        // shrinking to 5 has to free 5, the biggest entry is enough
        HPX_TEST(c.reserve(5));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(5), c.size());
        HPX_TEST(c.holds_key(0));
        HPX_TEST(!c.holds_key(1));
        HPX_TEST(c.holds_key(2));
    }

    // with std::greater, size_entry discards the smallest entries first
    {
        using entry_type = hpx::util::cache::entries::size_entry<int>;
        using cache_type = hpx::util::cache::local_cache<int, entry_type,
            std::greater<entry_type>>;

        cache_type c(10);

        HPX_TEST(c.insert(0, entry_type(0, 2)));
        HPX_TEST(c.insert(1, entry_type(1, 5)));
        HPX_TEST(c.insert(2, entry_type(2, 3)));

        // shrinking to 8 has to free 2, the smallest entry is enough
        HPX_TEST(c.reserve(8));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(8), c.size());
        HPX_TEST(!c.holds_key(0));
        HPX_TEST(c.holds_key(1));
        HPX_TEST(c.holds_key(2));
    }

    // lfu_entry discards the least frequently used entries first
    {
        using entry_type = hpx::util::cache::entries::lfu_entry<int>;
        using cache_type = hpx::util::cache::local_cache<int, entry_type>;

        cache_type c(3);

        HPX_TEST(c.insert(0, 0));
        HPX_TEST(c.insert(1, 1));
        HPX_TEST(c.insert(2, 2));

        // key 0 is used most often, key 2 not at all
        int value = 0;
        for (int i = 0; i != 3; ++i)
        {
            HPX_TEST(c.get_entry(0, value));
        }
        HPX_TEST(c.get_entry(1, value));

        HPX_TEST(c.reserve(2));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(2), c.size());
        HPX_TEST(c.holds_key(0));
        HPX_TEST(c.holds_key(1));
        HPX_TEST(!c.holds_key(2));
    }

    // with std::greater, lfu_entry discards the most frequently used entries
    // first
    {
        using entry_type = hpx::util::cache::entries::lfu_entry<int>;
        using cache_type = hpx::util::cache::local_cache<int, entry_type,
            std::greater<entry_type>>;

        cache_type c(3);

        HPX_TEST(c.insert(0, 0));
        HPX_TEST(c.insert(1, 1));
        HPX_TEST(c.insert(2, 2));

        // key 0 is used most often, key 2 not at all
        int value = 0;
        for (int i = 0; i != 3; ++i)
        {
            HPX_TEST(c.get_entry(0, value));
        }
        HPX_TEST(c.get_entry(1, value));

        HPX_TEST(c.reserve(2));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(2), c.size());
        HPX_TEST(!c.holds_key(0));
        HPX_TEST(c.holds_key(1));
        HPX_TEST(c.holds_key(2));
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_copy_and_move()
{
    using entry_type = hpx::util::cache::entries::lru_entry<int>;
    using cache_type = hpx::util::cache::local_cache<int, entry_type>;

    // copy construction and copy assignment rebind entry_heap_ to the copy's
    // storage so destroying or mutating the source does not leave dangling
    // iterators
    {
        cache_type assigned(1);
        HPX_TEST(assigned.insert(99, 990));

        std::unique_ptr<cache_type> copy_ptr;
        {
            cache_type orig(3);
            HPX_TEST(orig.insert(1, 10));
            HPX_TEST(orig.insert(2, 20));
            HPX_TEST(orig.insert(3, 30));

            int v = 0;
            HPX_TEST(orig.get_entry(1, v));
            HPX_TEST_EQ(10, v);

            copy_ptr = std::make_unique<cache_type>(orig);
            assigned = orig;

            // mutating the copy must not affect orig
            HPX_TEST_EQ(
                static_cast<cache_type::size_type>(3), copy_ptr->size());
            HPX_TEST(copy_ptr->reserve(2));
            HPX_TEST_EQ(static_cast<cache_type::size_type>(3), orig.size());
            HPX_TEST(orig.holds_key(1));
            HPX_TEST(orig.holds_key(2));
            HPX_TEST(orig.holds_key(3));
        }

        // orig is now destroyed; copy_ptr and assigned must remain valid
        int val = 0;
        HPX_TEST(!copy_ptr->holds_key(2));
        HPX_TEST(copy_ptr->get_entry(1, val));
        HPX_TEST_EQ(10, val);
        HPX_TEST(copy_ptr->get_entry(3, val));
        HPX_TEST_EQ(30, val);
        copy_ptr.reset();

        HPX_TEST_EQ(static_cast<cache_type::size_type>(3), assigned.size());
        HPX_TEST(assigned.reserve(2));
        HPX_TEST(!assigned.holds_key(2));
        HPX_TEST(assigned.get_entry(1, val));
        HPX_TEST_EQ(10, val);
        HPX_TEST(assigned.get_entry(3, val));
        HPX_TEST_EQ(30, val);
        HPX_TEST_EQ(static_cast<cache_type::size_type>(2), assigned.erase());
        HPX_TEST_EQ(static_cast<cache_type::size_type>(0), assigned.size());
    }

    // move construction and move assignment reset the moved-from size to zero
    {
        cache_type src(3);
        HPX_TEST(src.insert(1, 10));
        HPX_TEST(src.insert(2, 20));

        cache_type moved(std::move(src));
        // NOLINTBEGIN(bugprone-use-after-move)
        HPX_TEST_EQ(static_cast<cache_type::size_type>(0), src.size());
        HPX_TEST(src.reserve(1));
        HPX_TEST(src.insert(7, 70));
        HPX_TEST_EQ(static_cast<cache_type::size_type>(1), src.size());
        // NOLINTEND(bugprone-use-after-move)

        int val = 0;
        HPX_TEST_EQ(static_cast<cache_type::size_type>(2), moved.size());
        HPX_TEST(moved.get_entry(1, val));
        HPX_TEST_EQ(10, val);
        HPX_TEST(moved.get_entry(2, val));
        HPX_TEST_EQ(20, val);

        cache_type move_assigned(1);
        HPX_TEST(move_assigned.insert(5, 50));
        move_assigned = std::move(moved);
        // NOLINTBEGIN(bugprone-use-after-move)
        HPX_TEST_EQ(static_cast<cache_type::size_type>(0), moved.size());
        HPX_TEST(moved.reserve(1));
        // NOLINTEND(bugprone-use-after-move)

        HPX_TEST_EQ(
            static_cast<cache_type::size_type>(2), move_assigned.size());
        HPX_TEST(move_assigned.get_entry(1, val));
        HPX_TEST_EQ(10, val);
        HPX_TEST(move_assigned.get_entry(2, val));
        HPX_TEST_EQ(20, val);
    }

    // move assignment with unequal non-propagating allocators moves elements
    // individually and must rebind entry_heap_ to the destination storage
    {
        using pmr_storage_type = std::pmr::map<int, entry_type>;
        using pmr_cache_type = hpx::util::cache::local_cache<int, entry_type,
            std::less<entry_type>,
            hpx::util::cache::policies::always<entry_type>, pmr_storage_type>;

        auto make_pmr_cache = [](std::pmr::memory_resource* res,
                                  pmr_cache_type::size_type max_size) {
            auto* prev = std::pmr::set_default_resource(res);
            pmr_cache_type cache(max_size);
            std::pmr::set_default_resource(prev);
            return cache;
        };

        std::pmr::monotonic_buffer_resource dst_res;
        pmr_cache_type dst = make_pmr_cache(&dst_res, 1);
        HPX_TEST(dst.insert(99, 990));

        {
            std::pmr::monotonic_buffer_resource src_res;
            pmr_cache_type src = make_pmr_cache(&src_res, 3);
            HPX_TEST(src.insert(1, 10));
            HPX_TEST(src.insert(2, 20));
            HPX_TEST(src.insert(3, 30));

            int v = 0;
            HPX_TEST(src.get_entry(1, v));
            HPX_TEST_EQ(10, v);

            dst = std::move(src);
            // NOLINTBEGIN(bugprone-use-after-move)
            HPX_TEST_EQ(static_cast<pmr_cache_type::size_type>(0), src.size());
            // NOLINTEND(bugprone-use-after-move)
        }

        // src and src_res are destroyed; eviction, lookup, and erase on dst
        // must only dereference iterators into dst's own storage
        int val = 0;
        HPX_TEST_EQ(static_cast<pmr_cache_type::size_type>(3), dst.size());
        HPX_TEST(dst.reserve(2));
        HPX_TEST(!dst.holds_key(2));
        HPX_TEST(dst.get_entry(1, val));
        HPX_TEST_EQ(10, val);
        HPX_TEST(dst.get_entry(3, val));
        HPX_TEST_EQ(30, val);
        HPX_TEST_EQ(static_cast<pmr_cache_type::size_type>(2), dst.erase());
        HPX_TEST_EQ(static_cast<pmr_cache_type::size_type>(0), dst.size());
    }
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    test_lru_insert();
    test_lru_insert_with_touch();
    test_lru_clear();
    test_lru_erase_one();
    test_lru_update();
    test_lru_reserve();
    test_lru_free_space_order();
    test_lru_insert_oversize_entry();
    test_lru_insert_existing_key();
    test_update_entry_size();
    test_update_entry_size_no_room();
    test_lru_free_large_sizes();
    test_entry_eviction_order();
    test_copy_and_move();

    return hpx::util::report_errors();
}
