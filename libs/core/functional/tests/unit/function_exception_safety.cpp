//  Copyright (c) 2026 Hammad Hashmi
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// If the allocation of the heap buffer or the copy of a new target throws,
// hpx::function and hpx::move_only_function must be left empty and must not
// leak the heap buffer. This covers construction and assignment of a target
// of a different type; assigning a target of the same type reuses the
// storage of the old target and is not tested here.

#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <new>
#include <set>

///////////////////////////////////////////////////////////////////////////////
// Count the allocations that are not freed while counting is on. The next
// allocation throws std::bad_alloc if fail_next_allocation is set.
bool count_allocations = false;
bool fail_next_allocation = false;
long allocations = 0;

void* operator new(std::size_t size)
{
    if (fail_next_allocation)
    {
        fail_next_allocation = false;
        throw std::bad_alloc();
    }

    void* p = std::malloc(size != 0 ? size : 1);
    if (p == nullptr)
    {
        throw std::bad_alloc();
    }
    if (count_allocations)
    {
        ++allocations;
    }
    return p;
}

void operator delete(void* p) noexcept
{
    if (p != nullptr && count_allocations)
    {
        --allocations;
    }
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept
{
    ::operator delete(p);
}

///////////////////////////////////////////////////////////////////////////////
struct copy_error
{
};

bool throw_on_copy = false;

// the addresses of the callables that are alive
std::set<void const*> live_objects;

int live_count()
{
    return static_cast<int>(live_objects.size());
}

bool is_alive(void const* p)
{
    return live_objects.count(p) != 0;
}

// Size 1 is stored in the small buffer, size 64 on the heap. A callable whose
// move constructor may throw is stored on the heap as well. Tag makes
// different types of the same size.
template <std::size_t Size, int Tag, bool NothrowMove = true>
struct callable
{
    int value;
    unsigned char padding[Size] = {};

    explicit callable(int v)
      : value(v)
    {
        live_objects.insert(this);
    }

    callable(callable const& other)
      : value(other.value)
    {
        HPX_TEST(is_alive(&other));
        if (throw_on_copy)
        {
            throw copy_error();
        }
        live_objects.insert(this);
    }

    callable(callable&& other) noexcept(NothrowMove)
      : value(other.value)
    {
        HPX_TEST(is_alive(&other));
        live_objects.insert(this);
    }

    callable& operator=(callable const&) = delete;
    callable& operator=(callable&&) = delete;

    ~callable()
    {
        // destroyed exactly once
        HPX_TEST_EQ(live_objects.erase(this), static_cast<std::size_t>(1));
    }

    int operator()() const
    {
        HPX_TEST(is_alive(this));
        return value;
    }
};

using small_a = callable<1, 0>;
using small_b = callable<1, 1>;
using small_throwing_move = callable<1, 2, false>;
using big_a = callable<64, 0>;
using big_b = callable<64, 1>;

///////////////////////////////////////////////////////////////////////////////
enum class failure
{
    // the next allocation throws std::bad_alloc: the one of the heap buffer,
    // or the one in the copy constructor of a target in the small buffer
    allocation,
    // the copy constructor of the target throws
    copy
};

// op must throw because of the failure
template <typename Op>
void expect_failure(failure const what, Op&& op)
{
    bool caught = false;
    if (what == failure::allocation)
    {
        fail_next_allocation = true;
    }
    else
    {
        throw_on_copy = true;
    }

    try
    {
        op();
    }
    catch (std::bad_alloc const&)
    {
        caught = what == failure::allocation;
    }
    catch (copy_error const&)
    {
        caught = what == failure::copy;
    }

    fail_next_allocation = false;
    throw_on_copy = false;
    HPX_TEST(caught);
}

void start_counting()
{
    allocations = 0;
    count_allocations = true;
}

// nothing leaked since start_counting
void stop_counting()
{
    count_allocations = false;
    HPX_TEST_EQ(allocations, 0L);
    HPX_TEST_EQ(live_count(), 0);
}

///////////////////////////////////////////////////////////////////////////////
// Function f(c), the target of f is a copy of c
template <typename Function, typename T>
void test_construction(failure const what)
{
    start_counting();
    {
        T const c(1);
        expect_failure(what, [&] { Function f(c); });
        HPX_TEST_EQ(live_count(), 1);
    }
    stop_counting();
}

// hpx::function g(f)
template <typename T>
void test_copy_construction(failure const what)
{
    start_counting();
    {
        hpx::function<int()> const f = T(1);
        expect_failure(what, [&] { hpx::function<int()> g(f); });
        HPX_TEST_EQ(f(), 1);
        HPX_TEST_EQ(live_count(), 1);
    }
    stop_counting();
}

// f = c and f.assign(c), the target of f has another type than c
template <typename Function, typename Old, typename New>
void test_assign(failure const what)
{
    for (bool const use_assign : {false, true})
    {
        start_counting();
        {
            New const c(2);
            Function f = Old(1);
            HPX_TEST_EQ(live_count(), 2);

            expect_failure(what, [&] {
                if (use_assign)
                    f.assign(c);
                else
                    f = c;
            });

            // the old target was destroyed
            HPX_TEST(f.empty());
            HPX_TEST_EQ(live_count(), 1);

            f = c;
            HPX_TEST_EQ(f(), 2);
            HPX_TEST_EQ(live_count(), 2);
        }
        stop_counting();
    }
}

template <typename Function>
void test_assign(failure const what)
{
    test_assign<Function, small_a, small_b>(what);
    test_assign<Function, small_a, small_throwing_move>(what);
    test_assign<Function, small_a, big_b>(what);
    test_assign<Function, big_a, small_b>(what);
    test_assign<Function, big_a, small_throwing_move>(what);
    test_assign<Function, big_a, big_b>(what);
}

// f = g, the targets of f and g have different types
template <typename Old, typename New>
void test_copy_assignment(failure const what)
{
    start_counting();
    {
        hpx::function<int()> const g = New(2);
        hpx::function<int()> f = Old(1);
        HPX_TEST_EQ(live_count(), 2);

        expect_failure(what, [&] { f = g; });

        // the old target was destroyed
        HPX_TEST(f.empty());
        HPX_TEST_EQ(g(), 2);
        HPX_TEST_EQ(live_count(), 1);

        f = g;
        HPX_TEST_EQ(f(), 2);
        HPX_TEST_EQ(live_count(), 2);
    }
    stop_counting();
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    for (failure const what : {failure::allocation, failure::copy})
    {
        test_construction<hpx::function<int()>, small_a>(what);
        test_construction<hpx::function<int()>, small_throwing_move>(what);
        test_construction<hpx::function<int()>, big_a>(what);
        test_construction<hpx::move_only_function<int()>, small_a>(what);
        test_construction<hpx::move_only_function<int()>, small_throwing_move>(
            what);
        test_construction<hpx::move_only_function<int()>, big_a>(what);

        test_copy_construction<small_a>(what);
        test_copy_construction<small_throwing_move>(what);
        test_copy_construction<big_a>(what);

        test_assign<hpx::function<int()>>(what);
        test_assign<hpx::move_only_function<int()>>(what);

        test_copy_assignment<small_a, small_b>(what);
        test_copy_assignment<small_a, small_throwing_move>(what);
        test_copy_assignment<small_a, big_b>(what);
        test_copy_assignment<big_a, small_b>(what);
        test_copy_assignment<big_a, small_throwing_move>(what);
        test_copy_assignment<big_a, big_b>(what);
    }

    return hpx::util::report_errors();
}
