//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// destroy and destroy_n called with the vectorpack policies destroy the objects
// one by one, whatever their type.

#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/memory.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

std::atomic<std::size_t> destroyed(0);

struct counted
{
    int value = 0;

    ~counted()
    {
        ++destroyed;
    }
};

constexpr std::size_t size = 10007;

template <typename T, typename ExPolicy>
void test_destroy(ExPolicy const& policy, std::size_t const expected)
{
    std::allocator<T> alloc;
    T* const p = alloc.allocate(size);

    destroyed = 0;
    std::uninitialized_value_construct_n(p, size);
    hpx::destroy(policy, p, p + size);
    HPX_TEST_EQ(destroyed.load(), expected);

    destroyed = 0;
    std::uninitialized_value_construct_n(p, size);
    HPX_TEST(hpx::destroy_n(policy, p, size) == p + size);
    HPX_TEST_EQ(destroyed.load(), expected);

    alloc.deallocate(p, size);
}

template <typename ExPolicy>
void test_policy(ExPolicy const& policy)
{
    test_destroy<counted>(policy, size);
    test_destroy<int>(policy, 0);
    test_destroy<double>(policy, 0);
}

int hpx_main()
{
    test_policy(hpx::execution::simd);
    test_policy(hpx::execution::par_simd);
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};
    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
