//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parallel algorithms that construct elements, for the kinds of elements
// they treat differently: trivially copyable ones, ones whose construction
// can't throw, ones without anything to destroy, and ones that have to be
// destroyed again if constructing another one throws

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/memory.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include "test_utils.hpp"

constexpr std::size_t sizes[] = {1, 10, 1007, 100003};

std::atomic<std::ptrdiff_t> alive(0);
std::atomic<std::ptrdiff_t> until_throw(-1);

// Whether the given number of objects is alive. A task may hold its copy of the
// value to fill with for a moment after the algorithm has returned.
bool is_alive(std::ptrdiff_t const expected)
{
    auto const end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (alive.load() != expected && std::chrono::steady_clock::now() < end)
    {
        hpx::this_thread::yield();
    }
    return alive.load() == expected;
}

void maybe_throw()
{
    if (until_throw.load() >= 0 && until_throw.fetch_sub(1) == 0)
    {
        throw std::runtime_error("construction failed");
    }
}

// Counts the objects alive. Its construction may throw unless Nothrow is set.
template <bool Nothrow>
struct counted
{
    std::size_t value;

    counted() noexcept(Nothrow)
      : counted(std::size_t(42))
    {
    }
    explicit counted(std::size_t const v) noexcept(Nothrow)
      : value(v)
    {
        if constexpr (!Nothrow)
        {
            maybe_throw();
        }
        ++alive;
    }
    counted(counted const& rhs) noexcept(Nothrow)
      : counted(rhs.value)
    {
    }
    counted(counted&& rhs) noexcept(Nothrow)
      : counted(rhs.value)
    {
    }
    counted& operator=(counted const&) = default;
    counted& operator=(counted&&) = default;
    ~counted()
    {
        --alive;
    }
};

// Has nothing to destroy, but its construction may throw.
struct throwing
{
    std::size_t value;

    throwing()
      : throwing(std::size_t(42))
    {
    }
    explicit throwing(std::size_t const v)
      : value(v)
    {
        maybe_throw();
    }
    throwing(throwing const& rhs)
      : throwing(rhs.value)
    {
    }
    throwing& operator=(throwing const&) = default;
};
static_assert(std::is_trivially_destructible_v<throwing>);

std::size_t get(std::size_t const v)
{
    return v;
}

template <typename T>
    requires(!std::is_integral_v<T>)
std::size_t get(T const& v)
{
    return v.value;
}

// Memory for size elements between two others that have to stay untouched.
template <typename T>
struct storage
{
    static constexpr std::size_t guard = 0x5a5a5a5a;

    explicit storage(std::size_t const n)
      : size(n)
      , data(std::allocator<std::size_t>().allocate(n + 2))
    {
        static_assert(sizeof(T) == sizeof(std::size_t));
        std::uninitialized_fill(data, data + size + 2, guard);
    }
    storage(storage const&) = delete;
    storage& operator=(storage const&) = delete;
    ~storage()
    {
        HPX_TEST_EQ(data[0], guard);
        HPX_TEST_EQ(data[size + 1], guard);
        std::allocator<std::size_t>().deallocate(data, size + 2);
    }

    T* begin() const
    {
        return reinterpret_cast<T*>(data + 1);
    }
    T* end() const
    {
        return begin() + size;
    }

    std::size_t size;
    std::size_t* data;
};

template <typename T>
std::vector<T> make_source(std::size_t const size)
{
    std::vector<T> source;
    source.reserve(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        source.emplace_back(i);
    }
    return source;
}

// Calls f(first, last, dest) for each algorithm; f has to construct all
// elements of dest, whose values are those value(i) gives. fill_value is what
// the elements are filled with.
template <typename T, typename ExPolicy, typename FillValue, typename F>
void for_each_algorithm(
    ExPolicy const& policy, FillValue const& fill_value, F&& f)
{
    auto const index = [](std::size_t const i) { return i; };
    auto const constant = [](std::size_t) { return std::size_t(42); };

    f(index, [&](T* first, T* last, T* dest) {
        return hpx::uninitialized_copy(policy, first, last, dest);
    });
    f(index, [&](T* first, T* last, T* dest) {
        return hpx::uninitialized_move(policy, first, last, dest);
    });
    f(constant, [&](T* first, T* last, T* dest) {
        hpx::uninitialized_fill(
            policy, dest, dest + (last - first), fill_value);
        return dest + (last - first);
    });
    f(constant, [&](T* first, T* last, T* dest) {
        return hpx::uninitialized_fill_n(
            policy, dest, last - first, fill_value);
    });
}

template <typename T, typename ExPolicy>
void test_values(ExPolicy const& policy)
{
    for (std::size_t const size : sizes)
    {
        std::vector<T> source = make_source<T>(size);
        auto const test = [&](auto&& value, auto&& construct) {
            storage<T> dest(size);
            std::ptrdiff_t const before = alive;
            HPX_TEST(construct(source.data(), source.data() + size,
                         dest.begin()) == dest.end());
            if constexpr (!std::is_trivially_destructible_v<T>)
            {
                HPX_TEST(is_alive(before + static_cast<std::ptrdiff_t>(size)));
            }
            std::size_t i = 0;
            HPX_TEST(std::all_of(dest.begin(), dest.end(),
                [&](T const& v) { return get(v) == value(i++); }));
            std::destroy(dest.begin(), dest.end());
        };
        for_each_algorithm<T>(policy, T(42), test);

        // elements of builtin types are set to zero
        test(
            [](std::size_t) {
                return std::size_t(std::is_integral_v<T> ? 0 : 42);
            },
            [&](T*, T*, T* dest) {
                hpx::uninitialized_value_construct(policy, dest, dest + size);
                return dest + size;
            });
        test(
            [](std::size_t) {
                return std::is_integral_v<T> ? storage<T>::guard :
                                               std::size_t(42);
            },
            [&](T*, T*, T* dest) {
                hpx::uninitialized_default_construct(policy, dest, dest + size);
                return dest + size;
            });

        // relocating destroys the elements of the source
        storage<T> from(size);
        std::uninitialized_copy(source.begin(), source.end(), from.begin());
        storage<T> dest(size);
        std::ptrdiff_t const before = alive;
        HPX_TEST(hpx::experimental::uninitialized_relocate(policy, from.begin(),
                     from.end(), dest.begin()) == dest.end());
        HPX_TEST(is_alive(before));
        std::size_t i = 0;
        HPX_TEST(std::all_of(dest.begin(), dest.end(),
            [&](T const& v) { return get(v) == i++; }));
        std::destroy(dest.begin(), dest.end());
    }
}

// Constructing one of the elements throws: the exception arrives and all
// elements that were constructed are destroyed again. (The elements are filled
// with a number, as the executors don't expect that copying the loop body, and
// the value it holds, throws.)
template <typename T, typename ExPolicy>
void test_throw(ExPolicy const& policy)
{
    for (std::size_t const size : sizes)
    {
        std::vector<T> source = make_source<T>(size);
        for_each_algorithm<T>(
            policy, std::size_t(42), [&](auto&&, auto&& construct) {
                storage<T> dest(size);
                std::ptrdiff_t const before = alive;
                bool caught = false;
                until_throw = static_cast<std::ptrdiff_t>(size / 2);
                try
                {
                    construct(
                        source.data(), source.data() + size, dest.begin());
                }
                catch (hpx::exception_list const& e)
                {
                    caught = e.size() != 0;
                }
                until_throw = -1;
                HPX_TEST(caught);
                HPX_TEST(is_alive(before));
            });
    }
}

// Trivially copyable, but the elements can't be constructed as copies of a
// value, and assigning a const one doesn't copy it.
struct special_copies
{
    std::size_t value;

    special_copies() = default;
    special_copies(special_copies const&) = delete;
    special_copies(special_copies&&) = default;
    special_copies& operator=(special_copies&) = default;

    template <typename U>
    special_copies& operator=(U const&)
    {
        value = 42;
        return *this;
    }
};
static_assert(std::is_trivially_copyable_v<special_copies>);

// The same for elements that can be constructed as copies.
struct special_assignment
{
    std::size_t value;

    special_assignment() = default;
    explicit special_assignment(std::size_t const v)
      : value(v)
    {
    }
    special_assignment(special_assignment const&) = default;
    special_assignment& operator=(special_assignment&) = default;

    template <typename U>
    special_assignment& operator=(U const&)
    {
        value = 42;
        return *this;
    }
};
static_assert(std::is_trivially_copyable_v<special_assignment>);

template <typename ExPolicy>
void test_special_copies(ExPolicy const& policy)
{
    for (std::size_t const size : sizes)
    {
        storage<special_copies> dest(size);
        hpx::uninitialized_value_construct(policy, dest.begin(), dest.end());
        HPX_TEST(std::all_of(dest.begin(), dest.end(),
            [](special_copies const& v) { return v.value == 0; }));

        auto const all = [](storage<special_assignment> const& s,
                             std::size_t const expected) {
            return std::all_of(
                s.begin(), s.end(), [=](special_assignment const& v) {
                    return v.value == expected;
                });
        };
        storage<special_assignment> values(size);
        hpx::uninitialized_value_construct(
            policy, values.begin(), values.end());
        HPX_TEST(all(values, 0));

        storage<special_assignment> filled(size);
        hpx::uninitialized_fill(
            policy, filled.begin(), filled.end(), special_assignment(7));
        HPX_TEST(all(filled, 7));
    }
}

// Constructing the elements can't throw, but the iterator does: the elements
// that were constructed are destroyed.
template <typename ExPolicy>
void test_throwing_iterator(ExPolicy const& policy)
{
    using element = counted<true>;
    for (std::size_t const size : sizes)
    {
        storage<element> dest(size);
        std::ptrdiff_t const before = alive;
        std::atomic<std::ptrdiff_t> count(
            static_cast<std::ptrdiff_t>(size / 2));
        test::decorated_iterator<element*,
            std::random_access_iterator_tag> const first(dest.begin(),
            [&count] {
                if (count.fetch_sub(1) == 0)
                {
                    throw std::runtime_error("iterator failed");
                }
            });

        bool caught = false;
        try
        {
            hpx::uninitialized_fill_n(policy, first, size, element(1));
        }
        catch (hpx::exception_list const&)
        {
            caught = true;
        }
        HPX_TEST(caught);
        HPX_TEST(is_alive(before));
    }
}

std::atomic<std::size_t> sync_calls(0);
std::atomic<std::size_t> other_calls(0);

// Counts how its functions are called.
struct counting_executor : hpx::execution::parallel_executor
{
    using base_type = hpx::execution::parallel_executor;

    template <typename F, typename... Ts>
    decltype(auto) sync_execute(F&& f, Ts&&... ts) const
    {
        ++sync_calls;
        return base_type::sync_execute(
            std::forward<F>(f), std::forward<Ts>(ts)...);
    }

    template <typename F, typename S, typename... Ts>
    decltype(auto) bulk_async_execute(F&& f, S const& shape, Ts&&... ts) const
    {
        ++other_calls;
        return base_type::bulk_async_execute(
            std::forward<F>(f), shape, std::forward<Ts>(ts)...);
    }
};

namespace hpx::execution::experimental {

    template <>
    struct is_one_way_executor<counting_executor> : std::true_type
    {
    };

    template <>
    struct is_two_way_executor<counting_executor> : std::true_type
    {
    };

    template <>
    struct is_bulk_one_way_executor<counting_executor> : std::true_type
    {
    };

    template <>
    struct is_bulk_two_way_executor<counting_executor> : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

// A few elements of a builtin type are constructed on one core, without tasks,
// if the number of cores depends on the size of the loop.
void test_one_core()
{
    auto const policy =
        hpx::execution::par.on(counting_executor())
            .with(hpx::execution::experimental::task_size_chunk_size());
    std::vector<std::size_t> source(10);
    std::iota(source.begin(), source.end(), std::size_t(0));

    for_each_algorithm<std::size_t>(
        policy, std::size_t(42), [&](auto&&, auto&& construct) {
            storage<std::size_t> dest(source.size());
            sync_calls = 0;
            other_calls = 0;
            construct(
                source.data(), source.data() + source.size(), dest.begin());
            HPX_TEST_EQ(sync_calls.load(), std::size_t(1));
            HPX_TEST_EQ(other_calls.load(), std::size_t(0));
        });
}

template <typename ExPolicy>
void test_all(ExPolicy const& policy)
{
    test_values<std::size_t>(policy);
    test_values<counted<true>>(policy);
    test_values<counted<false>>(policy);
    test_values<throwing>(policy);

    // (an exception terminates the program for the unsequenced policies)
    if constexpr (!hpx::is_unsequenced_execution_policy_v<ExPolicy>)
    {
        test_throw<counted<false>>(policy);
        test_throw<throwing>(policy);
    }
}

int hpx_main()
{
    using namespace hpx::execution;

    test_all(par);
    test_all(par_unseq);
    test_all(par.on(parallel_executor()));
    test_all(par.on(
        hpx::execution::experimental::shared_suspending_fork_join_executor()));
    test_special_copies(par);
    test_throwing_iterator(par);
    test_one_core();

    HPX_TEST(is_alive(0));
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
