//  Copyright (c) 2026 Abhishek Kumar
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/compute_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>

///////////////////////////////////////////////////////////////////////////////
template <typename Vector>
void test_values(
    Vector const& v, std::size_t first, std::size_t last, int value)
{
    for (std::size_t i = first; i != last; ++i)
    {
        HPX_TEST_EQ(v[i], value);
    }
}

template <typename Allocator>
void test_resize(Allocator const& alloc)
{
    hpx::compute::vector<int, Allocator> v(4, 1, alloc);

    // beyond capacity(), default-inserted
    v.resize(10);
    HPX_TEST_EQ(v.size(), static_cast<std::size_t>(10));
    HPX_TEST_LTE(static_cast<std::size_t>(10), v.capacity());
    test_values(v, 0, 4, 1);
    test_values(v, 4, 10, 0);

    // shrinking keeps the capacity
    std::size_t const capacity = v.capacity();
    v.resize(2);
    HPX_TEST_EQ(v.size(), static_cast<std::size_t>(2));
    HPX_TEST_EQ(v.capacity(), capacity);
    test_values(v, 0, 2, 1);

    // within capacity(), copies of the value
    v.resize(6, 7);
    HPX_TEST_EQ(v.size(), static_cast<std::size_t>(6));
    HPX_TEST_EQ(v.capacity(), capacity);
    test_values(v, 0, 2, 1);
    test_values(v, 2, 6, 7);

    // beyond capacity(), copies of the value
    v.resize(capacity + 5, 3);
    HPX_TEST_EQ(v.size(), capacity + 5);
    test_values(v, 0, 2, 1);
    test_values(v, 2, 6, 7);
    test_values(v, 6, capacity + 5, 3);

    v.resize(0);
    HPX_TEST(v.empty());
    HPX_TEST_LTE(capacity + 5, v.capacity());
}

void test_resize_empty()
{
    hpx::compute::vector<int> v;
    v.resize(0);
    HPX_TEST(v.empty());
    HPX_TEST_EQ(v.capacity(), static_cast<std::size_t>(0));

    v.resize(3, 5);
    HPX_TEST_EQ(v.size(), static_cast<std::size_t>(3));
    test_values(v, 0, 3, 5);
}

// the value may be an element of the vector itself
void test_resize_own_element()
{
    hpx::compute::vector<int> v(3, 42);
    v.resize(v.capacity() + 4, v[0]);
    test_values(v, 0, v.size(), 42);

    v.resize(2);
    v.resize(5, v[1]);
    test_values(v, 0, v.size(), 42);
}

// a move-only type can be default-inserted, by the constructor and by resize
void test_resize_move_only()
{
    hpx::compute::vector<std::unique_ptr<int>> v(3);
    HPX_TEST_EQ(v.size(), static_cast<std::size_t>(3));
    for (std::size_t i = 0; i != v.size(); ++i)
    {
        HPX_TEST(v[i] == nullptr);
    }

    v[0] = std::make_unique<int>(1);
    v[2] = std::make_unique<int>(3);

    // beyond capacity(), the old elements are moved over
    v.resize(6);
    HPX_TEST_EQ(v.size(), static_cast<std::size_t>(6));
    HPX_TEST(v[0] != nullptr && *v[0] == 1);
    HPX_TEST(v[1] == nullptr);
    HPX_TEST(v[2] != nullptr && *v[2] == 3);
    for (std::size_t i = 3; i != v.size(); ++i)
    {
        HPX_TEST(v[i] == nullptr);
    }

    v.resize(1);
    HPX_TEST_EQ(v.size(), static_cast<std::size_t>(1));
    HPX_TEST(v[0] != nullptr && *v[0] == 1);

    // within capacity()
    v.resize(4);
    HPX_TEST_EQ(v.size(), static_cast<std::size_t>(4));
    HPX_TEST(v[0] != nullptr && *v[0] == 1);
    for (std::size_t i = 1; i != v.size(); ++i)
    {
        HPX_TEST(v[i] == nullptr);
    }
}

///////////////////////////////////////////////////////////////////////////////
// arguments that bind only as rvalues still work with the fallback
// bulk_construct (std::allocator has no bulk_construct of its own)
struct from_rvalue
{
    explicit from_rvalue(int&& v) noexcept
      : value(v)
    {
    }

    int value;
};

struct from_unique_ptr
{
    explicit from_unique_ptr(std::unique_ptr<int> p) noexcept
      : value(*p)
    {
    }

    int value;
};

template <typename T, typename... Ts>
void test_bulk_construct(int expected, Ts&&... vs)
{
    using allocator_type = std::allocator<T>;
    using traits = hpx::compute::traits::allocator_traits<allocator_type>;

    allocator_type alloc;
    T* p = traits::allocate(alloc, 3);
    traits::bulk_construct(alloc, p, 3, std::forward<Ts>(vs)...);
    for (std::size_t i = 0; i != 3; ++i)
    {
        HPX_TEST_EQ(p[i].value, expected);
    }
    traits::bulk_destroy(alloc, p, 3);
    traits::deallocate(alloc, p, 3);
}

void test_bulk_construct_rvalue_arguments()
{
    test_bulk_construct<from_rvalue>(42, 42);
    test_bulk_construct<from_unique_ptr>(7, std::make_unique<int>(7));
}

///////////////////////////////////////////////////////////////////////////////
// counts the live objects and how often one was moved
struct counted
{
    static int alive;
    static int moves;

    explicit counted(int v = 0) noexcept
      : value(v)
    {
        ++alive;
    }

    counted(counted const& rhs) noexcept
      : value(rhs.value)
    {
        ++alive;
    }

    counted(counted&& rhs) noexcept
      : value(rhs.value)
    {
        ++moves;
        ++alive;
    }

    counted& operator=(counted const&) = default;
    counted& operator=(counted&&) = default;

    ~counted()
    {
        --alive;
    }

    int value;
};

int counted::alive = 0;
int counted::moves = 0;

void test_resize_lifetimes()
{
    {
        hpx::compute::vector<counted> v(4, counted(1));
        HPX_TEST_EQ(counted::alive, 4);

        v.resize(2);
        HPX_TEST_EQ(counted::alive, 2);

        v.resize(3, counted(2));
        HPX_TEST_EQ(counted::alive, 3);

        // the elements are moved into the new storage, not copied
        counted::moves = 0;
        v.resize(v.capacity() + 2);
        HPX_TEST_EQ(counted::moves, 3);
        HPX_TEST_EQ(counted::alive, static_cast<int>(v.size()));
        HPX_TEST_EQ(v[0].value, 1);
        HPX_TEST_EQ(v[2].value, 2);
        HPX_TEST_EQ(v[3].value, 0);
    }
    HPX_TEST_EQ(counted::alive, 0);
}

///////////////////////////////////////////////////////////////////////////////
// the copy constructor throws once copies_until_throw reaches 0 (never if
// it's negative); there is no move constructor, so resize has to copy
struct may_throw
{
    static int alive;
    static int copies_until_throw;

    explicit may_throw(int v = 0) noexcept
      : value(v)
    {
        ++alive;
    }

    may_throw(may_throw const& rhs)
      : value(rhs.value)
    {
        if (copies_until_throw == 0)
        {
            throw std::runtime_error("may_throw: copy failed");
        }
        if (copies_until_throw > 0)
        {
            --copies_until_throw;
        }
        ++alive;
    }

    may_throw& operator=(may_throw const&) = default;

    ~may_throw()
    {
        --alive;
    }

    int value;
};

int may_throw::alive = 0;
int may_throw::copies_until_throw = -1;

// makes each copy resize does throw in turn: the vector has to be unchanged
// afterwards, and nothing may leak
void test_resize_strong_guarantee(std::size_t new_size)
{
    bool done = false;
    for (int copies = 0; !done; ++copies)
    {
        may_throw::copies_until_throw = -1;
        {
            hpx::compute::vector<may_throw> v(4, may_throw(1));
            v.resize(3);    // the capacity stays 4

            may_throw::copies_until_throw = copies;
            try
            {
                v.resize(new_size, may_throw(2));
                done = true;
            }
            catch (std::runtime_error const&)
            {
                HPX_TEST_EQ(v.size(), static_cast<std::size_t>(3));
                HPX_TEST_EQ(v.capacity(), static_cast<std::size_t>(4));
                HPX_TEST_EQ(may_throw::alive, 3);
            }
            may_throw::copies_until_throw = -1;

            for (std::size_t i = 0; i != 3; ++i)
            {
                HPX_TEST_EQ(v[i].value, 1);
            }
            if (done)
            {
                HPX_TEST_EQ(v.size(), new_size);
                for (std::size_t i = 3; i != new_size; ++i)
                {
                    HPX_TEST_EQ(v[i].value, 2);
                }
            }
        }
        HPX_TEST_EQ(may_throw::alive, 0);
    }
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    test_resize(std::allocator<int>());
    test_resize(hpx::compute::host::block_allocator<int>());
    test_resize_empty();
    test_resize_own_element();
    test_resize_move_only();
    test_bulk_construct_rvalue_arguments();
    test_resize_lifetimes();
    test_resize_strong_guarantee(4);    // within capacity()
    test_resize_strong_guarantee(8);    // beyond capacity()

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
