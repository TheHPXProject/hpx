//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The algorithms that take a contiguous iterator as a pointer do so for every
// iterator that models std::contiguous_iterator: copy and move take the
// address of an element whose operator& is deleted, keep volatile elements
// element-wise, and uninitialized_relocate compares the addresses of ranges
// whose iterators are of different types.

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <memory>
#include <numeric>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
template <typename T>
struct test_allocator
{
    using value_type = T;

    test_allocator() = default;

    template <typename U>
    constexpr explicit test_allocator(test_allocator<U> const&) noexcept
    {
    }

    T* allocate(std::size_t n)
    {
        return std::allocator<T>{}.allocate(n);
    }

    void deallocate(T* p, std::size_t n) noexcept
    {
        std::allocator<T>{}.deallocate(p, n);
    }

    friend constexpr bool operator==(
        test_allocator const&, test_allocator const&) noexcept
    {
        return true;
    }
};

// a trivially copyable type without an operator&
struct no_address
{
    int value = 0;

    no_address* operator&() = delete;
    no_address const* operator&() const = delete;

    friend bool operator==(no_address const& lhs, no_address const& rhs)
    {
        return lhs.value == rhs.value;
    }
};

static_assert(std::is_trivially_copyable_v<no_address>);

using vector_iterator = std::vector<int, test_allocator<int>>::iterator;
using no_address_iterator =
    std::vector<no_address, test_allocator<no_address>>::iterator;
using volatile_iterator = std::span<int volatile>::iterator;

template <typename Source, typename Dest>
using copy_category =
    typename hpx::traits::detail::pointer_copy_category<Source, Dest>::type;

template <typename Source, typename Dest>
using move_category =
    typename hpx::traits::detail::pointer_move_category<Source, Dest>::type;

// copied and moved with memmove
static_assert(std::is_same_v<copy_category<vector_iterator, vector_iterator>,
    hpx::traits::trivially_copyable_pointer_tag>);
static_assert(
    std::is_same_v<copy_category<no_address_iterator, no_address_iterator>,
        hpx::traits::trivially_copyable_pointer_tag>);

// volatile elements are copied and moved element by element
static_assert(std::is_same_v<copy_category<volatile_iterator, int*>,
    hpx::traits::general_pointer_tag>);
static_assert(std::is_same_v<copy_category<int*, volatile_iterator>,
    hpx::traits::general_pointer_tag>);
static_assert(std::is_same_v<move_category<volatile_iterator, int*>,
    hpx::traits::general_pointer_tag>);
static_assert(std::is_same_v<copy_category<int volatile*, int*>,
    hpx::traits::general_pointer_tag>);
static_assert(std::is_same_v<move_category<int*, int volatile*>,
    hpx::traits::general_pointer_tag>);

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy>
void test_copy(ExPolicy const& policy)
{
    constexpr std::size_t size = 1007;

    std::vector<no_address, test_allocator<no_address>> src(size), dst(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        src[i].value = static_cast<int>(i);
    }
    HPX_TEST(
        hpx::copy(policy, src.begin(), src.end(), dst.begin()) == dst.end());
    HPX_TEST(src == dst);

    std::vector<no_address, test_allocator<no_address>> moved(size);
    HPX_TEST(hpx::move(policy, dst.begin(), dst.end(), moved.begin()) ==
        moved.end());
    HPX_TEST(src == moved);

    std::vector<int> values(size);
    std::iota(values.begin(), values.end(), 0);
    std::vector<int> storage(size);
    std::span<int volatile> const view(storage.data(), size);
    hpx::copy(policy, values.begin(), values.end(), view.begin());
    std::vector<int> result(size);
    hpx::copy(policy, view.begin(), view.end(), result.begin());
    HPX_TEST(result == values);
}

// relocates empty ranges of value-initialized iterators: nothing is relocated,
// and dest is returned unchanged
template <typename T, typename ExPolicy, typename Dest>
void test_relocate_value_initialized(ExPolicy const& policy, Dest const dst)
{
    using iterator = typename std::vector<T>::iterator;
    HPX_TEST(hpx::experimental::uninitialized_relocate(
                 policy, iterator{}, iterator{}, dst) == dst);
    HPX_TEST(hpx::experimental::uninitialized_relocate_n(
                 policy, iterator{}, 0, dst) == dst);
    HPX_TEST(hpx::experimental::uninitialized_relocate_backward(
                 policy, iterator{}, iterator{}, dst) == dst);
}

// the same with a value-initialized destination, and with a scheduler
// executor, whose parallel algorithms don't return early for an empty range
template <typename T>
void test_relocate_value_initialized_dest()
{
    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;
    using iterator = typename std::vector<T>::iterator;

    test_relocate_value_initialized<T>(hpx::execution::seq, iterator{});
    test_relocate_value_initialized<T>(hpx::execution::par, iterator{});

    auto exec = ex::explicit_scheduler_executor(
        ex::thread_pool_policy_scheduler<hpx::launch>(hpx::launch::async));
    // (as the sender tests of the relocations: par.on(exec) without task
    // doesn't compile for them)
    auto const policy = hpx::execution::par(hpx::execution::task).on(exec);
    HPX_TEST(hpx::get<0>(
                 *tt::sync_wait(ex::just(iterator{}, iterator{}, iterator{}) |
                     hpx::experimental::uninitialized_relocate(policy))) ==
        iterator{});
    HPX_TEST(hpx::get<0>(*tt::sync_wait(ex::just(iterator{}, 0, iterator{}) |
                 hpx::experimental::uninitialized_relocate_n(policy))) ==
        iterator{});
    HPX_TEST(hpx::get<0>(*tt::sync_wait(
                 ex::just(iterator{}, iterator{}, iterator{}) |
                 hpx::experimental::uninitialized_relocate_backward(policy))) ==
        iterator{});
}

// relocates from a std::span of std::string (not trivially relocatable) to
// raw storage
template <typename ExPolicy>
void test_relocate(ExPolicy const& policy)
{
    constexpr std::size_t size = 1007;

    std::allocator<std::string> alloc;
    std::string* const src = alloc.allocate(size);
    std::string* const dst = alloc.allocate(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        std::construct_at(src + i, std::to_string(i));
    }

    std::span<std::string> const from(src, size);
    HPX_TEST(hpx::experimental::uninitialized_relocate(
                 policy, from.begin(), from.end(), dst) == dst + size);
    for (std::size_t i = 0; i != size; ++i)
    {
        HPX_TEST_EQ(dst[i], std::to_string(i));
    }

    // an empty range has nothing to relocate
    std::span<std::string> const empty;
    HPX_TEST(hpx::experimental::uninitialized_relocate(
                 policy, empty.begin(), empty.end(), dst) == dst);

    // nor one of value-initialized iterators, which may not be advanced (a
    // checked iterator rejects that); int takes the memmove path
    test_relocate_value_initialized<std::string>(policy, dst);
    int ints[1] = {};
    test_relocate_value_initialized<int>(policy, ints);

    std::destroy(dst, dst + size);
    alloc.deallocate(dst, size);
    alloc.deallocate(src, size);
}

int hpx_main()
{
    test_copy(hpx::execution::seq);
    test_copy(hpx::execution::par);

    test_relocate(hpx::execution::seq);
    test_relocate(hpx::execution::par);
    test_relocate_value_initialized_dest<std::string>();
    test_relocate_value_initialized_dest<int>();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
