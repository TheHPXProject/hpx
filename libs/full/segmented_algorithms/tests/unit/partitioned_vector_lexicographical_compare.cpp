//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_lexicographical_compare.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#include <functional>
#include <stdexcept>
#include <utility>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
#include <hpx/include/partitioned_vector.hpp>
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

struct throws_on_caller
{
    bool operator()(int a, int b) const
    {
        if (hpx::get_locality_id() == 0)
            throw std::runtime_error("comparison on caller");
        return a < b;
    }
};

int main()
{
    using namespace hpx::execution;
    auto sites = hpx::find_all_localities();
    hpx::partitioned_vector<int> left(15, 4, hpx::container_layout(3, sites));
    std::reverse(sites.begin(), sites.end());
    hpx::partitioned_vector<int> right(17, 4, hpx::container_layout(4, sites));
    auto const a = left.cbegin() + 1;
    auto const b = right.cbegin() + 2;

    HPX_TEST(!hpx::lexicographical_compare(a, a, b, b));
    HPX_TEST(hpx::lexicographical_compare(seq, a, a, b, b + 1));
    HPX_TEST(!hpx::lexicographical_compare(par, a, a + 1, b, b));
    HPX_TEST(!hpx::lexicographical_compare(par, a, a + 12, b, b + 12));
    HPX_TEST(
        hpx::lexicographical_compare(seq(task), a, a + 12, b, b + 13).get());
    HPX_TEST(
        !hpx::lexicographical_compare(par(task), a, a + 13, b, b + 12).get());

#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    HPX_TEST(
        hpx::lexicographical_compare(std::execution::seq, a, a + 2, b, b + 3));
    HPX_TEST(
        hpx::lexicographical_compare(std::execution::par, a, a + 2, b, b + 3));
#endif
    namespace ex = hpx::execution::experimental;
    auto exec = ex::explicit_scheduler_executor(ex::thread_pool_scheduler{});
    auto sender =
        hpx::lexicographical_compare(par(task).on(exec), a, a + 2, b, b + 3);
    auto result = hpx::this_thread::experimental::sync_wait(std::move(sender));
    HPX_TEST(result && hpx::get<0>(*result));

    // An earlier difference overrides a later one of the opposite sign.
    right[7] = 3;
    right[12] = 5;
    HPX_TEST(!hpx::lexicographical_compare(par, a, a + 12, b, b + 13));
    HPX_TEST(hpx::lexicographical_compare(
        par(task), a, a + 12, b, b + 13, std::greater<int>{})
            .get());
    right[7] = 4;
    HPX_TEST(hpx::lexicographical_compare(a, a + 11, b, b + 11));
    right[12] = 3;
    HPX_TEST(!hpx::lexicographical_compare(par, a, a + 11, b, b + 13));

#if defined(HPX_HAVE_DATAPAR)
    // Give the owner a full pack before the decision, and place an opposite
    // difference later in the same pack.
    hpx::partitioned_vector<int> x(256, 7, hpx::container_layout(2, sites));
    hpx::partitioned_vector<int> y(256, 7, hpx::container_layout(2, sites));
    HPX_TEST(!hpx::lexicographical_compare(
        par_simd, x.cbegin(), x.cend(), y.cbegin(), y.cend()));
    y[65] = 8;
    y[66] = 6;
    HPX_TEST(hpx::lexicographical_compare(
        par_simd, x.cbegin(), x.cend(), y.cbegin(), y.cend()));
    HPX_TEST(!hpx::lexicographical_compare(
        par_simd, y.cbegin(), y.cend(), x.cbegin(), x.cend()));
#endif

    auto f = hpx::lexicographical_compare(
        par(task), a, a + 12, b, b + 12, throws_on_caller{});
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
    if (sites.size() > 1)
    {
        // The left slice resides on the remote owner. A generic algorithm
        // dereferencing global iterators on the caller would throw here.
        right[1] = 7;
        HPX_TEST(hpx::lexicographical_compare(seq(task), left.cbegin() + 12,
            left.cbegin() + 14, right.cbegin(), right.cbegin() + 2,
            throws_on_caller{})
                .get());
    }
    return hpx::util::report_errors();
}
#endif
