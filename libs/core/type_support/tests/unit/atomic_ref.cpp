//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::atomic_ref: std::atomic_ref, or the class on the __atomic builtins
// where the standard library has none

#include <hpx/modules/testing.hpp>
#include <hpx/modules/type_support.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

struct pair_of_ints
{
    std::int32_t first;
    std::int32_t second;
};

template <typename T>
void test_integral()
{
    alignas(hpx::atomic_ref<T>::required_alignment) T value = 1;
    hpx::atomic_ref<T> const ref(value);

    HPX_TEST_EQ(ref.load(), T(1));
    ref.store(T(2), std::memory_order_release);
    HPX_TEST_EQ(ref.load(std::memory_order_acquire), T(2));
    HPX_TEST_EQ(value, T(2));

    HPX_TEST_EQ(ref.exchange(T(3)), T(2));
    HPX_TEST_EQ(static_cast<T>(ref), T(3));

    T expected = T(4);
    HPX_TEST(!ref.compare_exchange_strong(expected, T(5)));
    HPX_TEST_EQ(expected, T(3));
    HPX_TEST(ref.compare_exchange_strong(
        expected, T(5), std::memory_order_acq_rel, std::memory_order_acquire));
    HPX_TEST_EQ(value, T(5));

    expected = T(5);
    while (
        !ref.compare_exchange_weak(expected, T(6), std::memory_order_acq_rel))
    {
        HPX_TEST_EQ(expected, T(5));
    }
    HPX_TEST_EQ(value, T(6));

    HPX_TEST_EQ(ref.fetch_add(T(2)), T(6));
    HPX_TEST_EQ(ref.fetch_sub(T(1)), T(8));
    HPX_TEST_EQ(ref.fetch_and(T(3)), T(7));
    HPX_TEST_EQ(ref.fetch_or(T(4)), T(3));
    HPX_TEST_EQ(ref.fetch_xor(T(1)), T(7));
    HPX_TEST_EQ(value, T(6));

    ref = T(9);
    HPX_TEST_EQ(value, T(9));
}

void test_struct()
{
    alignas(hpx::atomic_ref<pair_of_ints>::required_alignment)
        pair_of_ints value{1, 2};
    hpx::atomic_ref<pair_of_ints> const ref(value);

    pair_of_ints const loaded = ref.load();
    HPX_TEST_EQ(loaded.first, 1);
    HPX_TEST_EQ(loaded.second, 2);

    pair_of_ints expected{1, 2};
    HPX_TEST(ref.compare_exchange_strong(expected, pair_of_ints{3, 4}));
    HPX_TEST_EQ(value.first, 3);
    HPX_TEST_EQ(value.second, 4);

    pair_of_ints const old = ref.exchange(pair_of_ints{5, 6});
    HPX_TEST_EQ(old.first, 3);
    HPX_TEST_EQ(value.second, 6);
}

// concurrent increments of a plain counter through atomic_ref
void test_concurrent()
{
    constexpr std::size_t num_threads = 4;
    constexpr int increments = 100000;

    alignas(hpx::atomic_ref<int>::required_alignment) int counter = 0;

    std::vector<std::thread> threads;
    threads.reserve(num_threads);
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        threads.emplace_back([&counter] {
            hpx::atomic_ref<int> const ref(counter);
            for (int j = 0; j != increments; ++j)
            {
                ref.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto& t : threads)
    {
        t.join();
    }

    HPX_TEST_EQ(counter, static_cast<int>(num_threads) * increments);
}

int main()
{
    test_integral<unsigned char>();
    test_integral<std::uint16_t>();
    test_integral<int>();
    test_integral<std::int64_t>();
    test_struct();
    test_concurrent();

    return hpx::util::report_errors();
}
