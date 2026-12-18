//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <mutex>
#include <set>
#include <type_traits>
#include <vector>

struct locks_only;
struct with_counter;

using plain_pool = hpx::spinlock_pool<locks_only>;
using counter_pool = hpx::spinlock_pool<with_counter, 16, std::size_t>;

// the pool without data is the default
static_assert(std::is_same_v<plain_pool,
    hpx::spinlock_pool<locks_only, HPX_HAVE_SPINLOCK_POOL_NUM, void>>);

template <typename Pool>
void test_locks()
{
    int i = 0;
    HPX_TEST_EQ(&Pool::spinlock_for(&i), &Pool::spinlock_for(&i));
    HPX_TEST_EQ(&Pool::spinlock_for(&i), &Pool::entry_for(&i).mtx);

    hpx::spinlock& mtx = Pool::spinlock_for(&i);
    {
        typename Pool::scoped_lock l(&i);
        HPX_TEST(!mtx.try_lock());
    }
    HPX_TEST(mtx.try_lock());
    mtx.unlock();
}

void test_entries()
{
    // every entry is visited once, and its data was initialized
    std::set<void const*> entries;
    counter_pool::for_each_entry([&](auto& e) {
        HPX_TEST_EQ(e.data, static_cast<std::size_t>(0));
        entries.insert(&e);
    });
    HPX_TEST_EQ(entries.size(), static_cast<std::size_t>(16));

    // an address always selects the same one of them, and several are used
    std::vector<int> objects(1000);
    std::set<void const*> used;
    for (int const& o : objects)
    {
        auto& e = counter_pool::entry_for(&o);
        HPX_TEST_EQ(&e, &counter_pool::entry_for(&o));
        HPX_TEST(entries.contains(&e));
        used.insert(&e);
    }
    HPX_TEST_LT(static_cast<std::size_t>(1), used.size());
}

// the lock of an entry protects its data
void test_concurrent_updates()
{
    constexpr std::size_t num_tasks = 8;
    constexpr std::size_t num_updates = 10000;

    std::vector<int> objects(num_updates);
    std::vector<hpx::future<void>> tasks;
    for (std::size_t t = 0; t != num_tasks; ++t)
    {
        tasks.push_back(hpx::async([&] {
            for (int const& o : objects)
            {
                auto& e = counter_pool::entry_for(&o);
                std::lock_guard<hpx::spinlock> l(e.mtx);
                ++e.data;
            }
        }));
    }
    hpx::wait_all(tasks);

    std::size_t sum = 0;
    counter_pool::for_each_entry([&](auto& e) {
        std::lock_guard<hpx::spinlock> l(e.mtx);
        sum += e.data;
    });
    HPX_TEST_EQ(sum, num_tasks * num_updates);
}

int hpx_main()
{
    test_locks<plain_pool>();
    test_locks<counter_pool>();
    test_entries();
    test_concurrent_updates();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
