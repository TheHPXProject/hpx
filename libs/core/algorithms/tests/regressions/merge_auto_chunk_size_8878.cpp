//  Copyright (c) 2026 vivs24307-maker
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// #8878: merge failed to compile with executor parameters that measure a
// testing chunk first (auto_chunk_size, persistent_auto_chunk_size). Its loop
// body runs on the chunks of its reshape function, which the testing chunk
// doesn't go through.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <random>
#include <vector>

using vec = std::vector<int>;

template <typename Parameters>
void test_merge(Parameters const& params, vec const& a, vec const& b)
{
    namespace ex = hpx::execution;

    vec expected(a.size() + b.size());
    std::merge(a.begin(), a.end(), b.begin(), b.end(), expected.begin());

    {
        vec r(a.size() + b.size());
        auto const result = hpx::merge(ex::par.with(params), a.begin(), a.end(),
            b.begin(), b.end(), r.begin());
        HPX_TEST(result == r.end());
        HPX_TEST(r == expected);
    }
    {
        vec r(a.size() + b.size());
        auto const result =
            hpx::ranges::merge(ex::par.with(params), a, b, r.begin());
        HPX_TEST(result.out == r.end());
        HPX_TEST(r == expected);
    }
    {
        vec r(a.size() + b.size());
        auto f = hpx::merge(ex::par(ex::task).with(params), a.begin(), a.end(),
            b.begin(), b.end(), r.begin());
        HPX_TEST(f.get() == r.end());
        HPX_TEST(r == expected);
    }
}

int hpx_main()
{
    namespace exp = hpx::execution::experimental;

    std::mt19937 gen(42);
    std::uniform_int_distribution<int> dist(0, 100);

    for (std::size_t size : {0, 1, 2, 7, 100, 1000, 10007})
    {
        vec a(size);
        vec b(size / 2 + 1);
        std::generate(a.begin(), a.end(), [&] { return dist(gen); });
        std::generate(b.begin(), b.end(), [&] { return dist(gen); });
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());

        test_merge(exp::auto_chunk_size(), a, b);
        test_merge(exp::auto_chunk_size(10), a, b);
        test_merge(exp::persistent_auto_chunk_size(), a, b);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
