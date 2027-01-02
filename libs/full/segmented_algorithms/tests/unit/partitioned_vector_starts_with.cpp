//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
#include <hpx/include/partitioned_vector.hpp>
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

struct same_last_digit
{
    bool operator()(int a, int b) const
    {
        return a % 10 == b % 10;
    }
};

struct throwing_equal
{
    bool operator()(int, int) const
    {
        throw std::runtime_error("comparison failed");
    }
};

int main()
{
    auto owners = hpx::find_all_localities();
    hpx::partitioned_vector<int> text(10, hpx::container_layout(3, owners));
    std::reverse(owners.begin(), owners.end());
    hpx::partitioned_vector<int> pattern(7, hpx::container_layout(2, owners));
    for (int i = 0; i != 10; ++i)
        text[i] = i;
    for (int i = 0; i != 7; ++i)
        pattern[i] = i + 0;

    using namespace hpx::execution;
    auto first = text.cbegin() + 1;
    auto last = text.cend() - 1;
    auto sub = pattern.cbegin() + 1;
    auto end = pattern.cend() - 1;
    HPX_TEST(hpx::starts_with(first, last, sub, end));
    HPX_TEST(hpx::starts_with(seq, first, first, end, end));
    HPX_TEST(!hpx::starts_with(par, sub, end, first, last));
    HPX_TEST(hpx::starts_with(par, first, last, sub, end));
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    HPX_TEST(hpx::starts_with(std::execution::seq, first, last, sub, end));
    HPX_TEST(hpx::starts_with(std::execution::par, first, last, sub, end));
#endif
    namespace ex = hpx::execution::experimental;
    auto exec = ex::explicit_scheduler_executor(ex::thread_pool_scheduler{});
    auto sender = hpx::starts_with(par(task).on(exec), first, last, sub, end);
    auto result = hpx::this_thread::experimental::sync_wait(std::move(sender));
    HPX_TEST(result && hpx::get<0>(*result));

    pattern[3] = 13;
    HPX_TEST(!hpx::starts_with(seq(task), first, last, sub, end).get());
    HPX_TEST(
        hpx::starts_with(par(task), first, last, sub, end, same_last_digit{})
            .get());
    auto f =
        hpx::starts_with(seq(task), first, last, sub, end, throwing_equal{});
    bool caught = false;
    try
    {
        f.get();
    }
    catch (hpx::exception_list const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    return hpx::util::report_errors();
}
#endif
