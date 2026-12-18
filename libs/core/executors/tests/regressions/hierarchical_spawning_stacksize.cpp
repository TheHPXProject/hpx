//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// All elements of a hierarchical bulk operation have to run on a stack of the
// size the executor asks for, also those that are run by the task that launches
// the other tasks of its part.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <numeric>
#include <vector>

using hpx::threads::thread_stacksize;

// 64 elements give parts larger than the hierarchical threshold of 7, their
// tasks are launched by a task for each part.
constexpr int size = 64;

template <typename Operation>
void test_stacksizes(thread_stacksize const expected, Operation&& operation)
{
    std::vector<thread_stacksize> used(size, thread_stacksize::unknown);
    operation(used);

    HPX_TEST_EQ(std::count(used.begin(), used.end(), expected),
        static_cast<std::ptrdiff_t>(size));
}

void test_stacksize(thread_stacksize const stacksize)
{
    namespace ex = hpx::parallel::execution;

    auto const exec = hpx::execution::experimental::with_stacksize(
        hpx::execution::parallel_executor_spawn_hierarchically(), stacksize);

    std::vector<int> shape(size);
    std::iota(shape.begin(), shape.end(), 0);

    auto const store = [](int i, std::vector<thread_stacksize>& used) {
        used[i] = hpx::threads::get_self_stacksize_enum();
    };
    auto const store_and_return = [=](int i,
                                      std::vector<thread_stacksize>& used) {
        store(i, used);
        return i;
    };

    test_stacksizes(stacksize, [&](auto& used) {
        ex::bulk_sync_execute(exec, store, shape, std::ref(used));
    });
    test_stacksizes(stacksize, [&](auto& used) {
        ex::bulk_async_execute(exec, store, shape, std::ref(used)).get();
    });
    test_stacksizes(stacksize, [&](auto& used) {
        ex::bulk_sync_execute(exec, store_and_return, shape, std::ref(used));
    });
    test_stacksizes(stacksize, [&](auto& used) {
        hpx::wait_all(ex::bulk_async_execute(
            exec, store_and_return, shape, std::ref(used)));
    });
}

int hpx_main()
{
    test_stacksize(thread_stacksize::small_);
    test_stacksize(thread_stacksize::medium);
    test_stacksize(thread_stacksize::large);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
