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
#include <cstring>
#include <limits>
#include <thread>
#include <type_traits>
#include <vector>

// aligned to its size, as a type for atomic_ref should be: with only its
// members' alignment, std::atomic_ref of clang with libstdc++ calls libatomic
struct alignas(8) pair_of_ints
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

    // the operators
    HPX_TEST_EQ(++ref, T(10));
    HPX_TEST_EQ(ref++, T(10));
    HPX_TEST_EQ(--ref, T(10));
    HPX_TEST_EQ(ref--, T(10));
    HPX_TEST_EQ(ref += T(3), T(12));
    HPX_TEST_EQ(ref -= T(2), T(10));
    HPX_TEST_EQ(ref &= T(6), T(2));
    HPX_TEST_EQ(ref |= T(5), T(7));
    HPX_TEST_EQ(ref ^= T(1), T(6));
    HPX_TEST_EQ(value, T(6));
}

// the operators wrap as the atomic operations do, without signed overflow
void test_wrap()
{
    alignas(hpx::atomic_ref<int>::required_alignment) int value =
        (std::numeric_limits<int>::max)();
    hpx::atomic_ref<int> const ref(value);

    HPX_TEST_EQ(++ref, (std::numeric_limits<int>::min)());
    HPX_TEST_EQ(--ref, (std::numeric_limits<int>::max)());
    HPX_TEST_EQ(ref += 1, (std::numeric_limits<int>::min)());
    HPX_TEST_EQ(ref -= 1, (std::numeric_limits<int>::max)());
}

void test_pointer()
{
    int values[8] = {};
    alignas(hpx::atomic_ref<int*>::required_alignment) int* ptr = values;
    hpx::atomic_ref<int*> const ref(ptr);

    HPX_TEST_EQ(ref.fetch_add(3), values);
    HPX_TEST_EQ(ptr, values + 3);
    HPX_TEST_EQ(ref.fetch_sub(1), values + 3);
    HPX_TEST_EQ(ptr, values + 2);
    HPX_TEST_EQ(++ref, values + 3);
    HPX_TEST_EQ(ref++, values + 3);
    HPX_TEST_EQ(--ref, values + 3);
    HPX_TEST_EQ(ref--, values + 3);
    HPX_TEST_EQ(ref += 4, values + 6);
    HPX_TEST_EQ(ref -= 5, values + 1);
}

template <typename T>
void test_floating_point()
{
    alignas(hpx::atomic_ref<T>::required_alignment) T value = T(1.5);
    hpx::atomic_ref<T> const ref(value);

    HPX_TEST_EQ(ref.fetch_add(T(2)), T(1.5));
    HPX_TEST_EQ(ref.fetch_sub(T(0.5)), T(3.5));
    HPX_TEST_EQ(ref += T(1), T(4));
    HPX_TEST_EQ(ref -= T(2), T(2));
    HPX_TEST_EQ(value, T(2));
}

// a trivially copyable type without a default constructor
struct no_default
{
    no_default() = delete;
    explicit no_default(int v) noexcept
      : n(v)
    {
    }

    int n;
};

void test_no_default_constructor()
{
    alignas(hpx::atomic_ref<no_default>::required_alignment)
        no_default value(1);
    hpx::atomic_ref<no_default> const ref(value);

    HPX_TEST_EQ(ref.load().n, 1);
    HPX_TEST_EQ(ref.exchange(no_default(2)).n, 1);
    HPX_TEST_EQ(value.n, 2);
}

#if !defined(HPX_HAVE_CXX20_ATOMIC_REF) && defined(__has_builtin)
#if __has_builtin(__builtin_clear_padding)
// compare-exchange compares value representations: a stored object whose
// padding differs from expected's is still equal to it
struct padded
{
    char a;
    std::int32_t b;
};

void test_padding()
{
    alignas(hpx::atomic_ref<padded>::required_alignment) padded value;
    std::memset(&value, 0xff, sizeof(value));
    value.a = 1;
    value.b = 2;
    hpx::atomic_ref<padded> const ref(value);

    padded expected;
    std::memset(&expected, 0, sizeof(expected));
    expected.a = 1;
    expected.b = 2;
    HPX_TEST(ref.compare_exchange_strong(expected, padded{3, 4}));
    HPX_TEST_EQ(value.a, 3);
    HPX_TEST_EQ(value.b, 4);

    // a weak compare-exchange in a loop succeeds as well
    std::memset(&value, 0xff, sizeof(value));
    value.a = 5;
    value.b = 6;
    std::memset(&expected, 0, sizeof(expected));
    expected.a = 5;
    expected.b = 6;
    while (!ref.compare_exchange_weak(expected, padded{7, 8}))
    {
        HPX_TEST_EQ(expected.a, 5);
        HPX_TEST_EQ(expected.b, 6);
    }
    HPX_TEST_EQ(value.a, 7);

    // a successful exchange leaves expected as it was, padding included
    std::memset(&value, 0xff, sizeof(value));
    value.a = 1;
    value.b = 2;
    std::memset(&expected, 0, sizeof(expected));
    expected.a = 1;
    expected.b = 2;
    padded const before = expected;
    HPX_TEST(ref.compare_exchange_strong(expected, padded{7, 8}));
    HPX_TEST(std::memcmp(&expected, &before, sizeof(padded)) == 0);

    // a different value still fails, and expected gets the stored value
    padded other{9, 9};
    HPX_TEST(!ref.compare_exchange_strong(other, padded{0, 0}));
    HPX_TEST_EQ(other.a, 7);
    HPX_TEST_EQ(other.b, 8);
}

// a padded type without copy assignment: a failed compare-exchange still
// gives expected the stored value
struct padded_no_assignment
{
    char a;
    std::int32_t b;

    padded_no_assignment(char a_, std::int32_t b_)
      : a(a_)
      , b(b_)
    {
    }

    padded_no_assignment(padded_no_assignment const&) = default;
    padded_no_assignment& operator=(padded_no_assignment const&) = delete;
};

void test_padding_no_assignment()
{
    alignas(hpx::atomic_ref<padded_no_assignment>::required_alignment)
        padded_no_assignment value{1, 2};
    hpx::atomic_ref<padded_no_assignment> const ref(value);

    padded_no_assignment expected{3, 4};
    HPX_TEST(!ref.compare_exchange_strong(expected, {5, 6}));
    HPX_TEST_EQ(expected.a, 1);
    HPX_TEST_EQ(expected.b, 2);
    HPX_TEST(ref.compare_exchange_strong(expected, {5, 6}));
    HPX_TEST_EQ(value.a, 5);
    HPX_TEST_EQ(value.b, 6);
}
#define HPX_ATOMIC_REF_TEST_PADDING
#endif
#endif

#if !defined(HPX_HAVE_CXX20_ATOMIC_REF)
// the referenced object may be const or volatile: the values are of the type
// without the qualifiers
void test_qualified()
{
    alignas(hpx::atomic_ref<int>::required_alignment) int const constant = 7;
    hpx::atomic_ref<int const> const const_ref(constant);
    static_assert(std::is_same_v<decltype(const_ref)::value_type, int>);
    HPX_TEST_EQ(const_ref.load(), 7);
    HPX_TEST_EQ(static_cast<int>(const_ref), 7);

    alignas(hpx::atomic_ref<int>::required_alignment) int volatile value = 1;
    hpx::atomic_ref<int volatile> const volatile_ref(value);
    static_assert(std::is_same_v<decltype(volatile_ref)::value_type, int>);
    HPX_TEST_EQ(volatile_ref.load(), 1);
    volatile_ref.store(2);
    HPX_TEST_EQ(volatile_ref.exchange(3), 2);
    int expected = 3;
    HPX_TEST(volatile_ref.compare_exchange_strong(expected, 4));
    HPX_TEST_EQ(++volatile_ref, 5);
    HPX_TEST_EQ(value, 5);
}
#define HPX_ATOMIC_REF_TEST_QUALIFIED
#endif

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
    test_wrap();
    test_pointer();
    test_floating_point<float>();
    test_floating_point<double>();
    test_struct();
    test_no_default_constructor();
#if defined(HPX_ATOMIC_REF_TEST_PADDING)
    test_padding();
    test_padding_no_assignment();
#endif
#if defined(HPX_ATOMIC_REF_TEST_QUALIFIED)
    test_qualified();
#endif
    test_concurrent();

    return hpx::util::report_errors();
}
