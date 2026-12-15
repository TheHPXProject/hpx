//  Copyright (c) 2026 Aryan K. Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <new>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct allocation_failure
{
    static inline bool fail_next_allocation = false;
};

template <typename T>
struct throwing_allocator : allocation_failure
{
    using value_type = T;
    using propagate_on_container_move_assignment = std::false_type;

    int id = 0;

    throwing_allocator() = default;

    explicit throwing_allocator(int id)
      : id(id)
    {
    }

    template <typename U>
    throwing_allocator(throwing_allocator<U> const& other)
      : id(other.id)
    {
    }

    T* allocate(std::size_t count)
    {
        if (fail_next_allocation)
        {
            fail_next_allocation = false;
            throw std::bad_alloc();
        }
        return std::allocator<T>{}.allocate(count);
    }

    void deallocate(T* ptr, std::size_t count)
    {
        std::allocator<T>{}.deallocate(ptr, count);
    }

    template <typename U>
    bool operator==(throwing_allocator<U> const& other) const noexcept
    {
        return id == other.id;
    }
};

using vector_allocator = throwing_allocator<int>;
using vector_type = hpx::concurrent::concurrent_vector<int, vector_allocator>;
using underlying_vector = std::vector<int, vector_allocator>;

using map_allocator = throwing_allocator<std::pair<int const, int>>;
using map_type = hpx::concurrent::concurrent_unordered_map<int, int,
    std::hash<int>, std::equal_to<int>, map_allocator>;
using underlying_map = std::unordered_map<int, int, std::hash<int>,
    std::equal_to<int>, map_allocator>;

using set_allocator = throwing_allocator<int>;
using set_type = hpx::concurrent::concurrent_unordered_set<int, std::hash<int>,
    std::equal_to<int>, set_allocator>;
using underlying_set =
    std::unordered_set<int, std::hash<int>, std::equal_to<int>, set_allocator>;

static_assert(std::is_nothrow_move_assignable_v<vector_type> ==
    std::is_nothrow_move_assignable_v<underlying_vector>);
static_assert(std::is_nothrow_move_assignable_v<map_type> ==
    std::is_nothrow_move_assignable_v<underlying_map>);
static_assert(std::is_nothrow_move_assignable_v<set_type> ==
    std::is_nothrow_move_assignable_v<underlying_set>);
static_assert(std::is_nothrow_move_assignable_v<
                  hpx::concurrent::concurrent_vector<int>> ==
    std::is_nothrow_move_assignable_v<std::vector<int>>);
static_assert(std::is_nothrow_move_assignable_v<
                  hpx::concurrent::concurrent_unordered_map<int, int>> ==
    std::is_nothrow_move_assignable_v<std::unordered_map<int, int>>);
static_assert(std::is_nothrow_move_assignable_v<
                  hpx::concurrent::concurrent_unordered_set<int>> ==
    std::is_nothrow_move_assignable_v<std::unordered_set<int>>);

template <typename Container>
void test_allocation_failure(Container& destination, Container& source)
{
    allocation_failure::fail_next_allocation = true;
    bool caught_bad_alloc = false;
    try
    {
        destination = std::move(source);
    }
    catch (std::bad_alloc const&)
    {
        caught_bad_alloc = true;
    }
    allocation_failure::fail_next_allocation = false;
    HPX_TEST(caught_bad_alloc);
}

int main()
{
    {
        vector_type source(vector_allocator{1});
        source.push_back(42);
        vector_type destination(vector_allocator{2});
        test_allocation_failure(destination, source);
    }

    {
        map_type source(map_allocator{1});
        source.insert({1, 42});
        map_type destination(map_allocator{2});
        test_allocation_failure(destination, source);
    }

    {
        set_type source(set_allocator{1});
        source.insert(42);
        set_type destination(set_allocator{2});
        test_allocation_failure(destination, source);
    }

    return hpx::util::report_errors();
}
