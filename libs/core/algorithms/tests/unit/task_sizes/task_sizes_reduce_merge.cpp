//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <complex>
#include <functional>
#include <vector>

#include "task_size_checks.hpp"

using hpx::threads::task_size;
using task_size_checks::check_only_size;

// The size of the task of a merge of 64 ints under par(task) with the given
// comparator: small with merge's iteration factor (6: which input the next
// element comes from depends on each comparison), nano where a datapar
// backend's vector kernel merges the ints (see datapar_merge_applies), as it
// handles a pack of output elements in a step of the size of a comparison.
template <typename Comp>
constexpr task_size merge_of_64_ints_size()
{
#if defined(HPX_HAVE_DATAPAR)
    using iter = std::vector<int>::iterator;
    if constexpr (hpx::parallel::detail::datapar_merge_applies<
                      hpx::execution::parallel_task_policy, iter, iter, iter,
                      Comp, hpx::identity, hpx::identity>())
    {
        return task_size::nano;
    }
#endif
    return task_size::small_;
}

// The size of the task of a reduction (reduce or transform_reduce) of 20000
// floats in chunks of 200 with std::plus<> and the given conversion of the
// elements of the ranges of Iters: medium with the factor of the scalar loop,
// where each addition waits for the one before (9/2, or 9/4 with two ranges,
// see iteration_factors::reduce), small where a datapar backend's vector
// kernel adds the floats (see datapar_reduce_applies), which takes the time of
// their bytes.
template <typename Convert, typename... Iters>
constexpr task_size reduce_of_20000_floats_size()
{
#if defined(HPX_HAVE_DATAPAR)
    if constexpr (hpx::parallel::detail::datapar_reduce_applies<
                      hpx::execution::parallel_task_policy, float, std::plus<>,
                      Convert, Iters...>())
    {
        return task_size::small_;
    }
#endif
    return task_size::medium;
}

// The worker tasks of reduce, transform_reduce and merge have the size of the
// reduction, the transformation and the comparison.
//
// The sizes are counted when the scheduler creates a thread (see
// task_size_checks.hpp). The task policy makes the algorithms asynchronous,
// they return a future: with a synchronous policy, the executor would run the
// queue of the calling thread inline instead of creating a thread for it, and
// with a single worker that is the only queue, so no thread would be counted.
void test_algorithm_sizes()
{
    auto const policy = hpx::execution::par(hpx::execution::task);
    std::vector<int> v(16, 1);
    std::vector<int> merged(32);

    auto const plus = [](int a, int b) { return a + b; };
    auto const identity = [](int i) { return i; };
    auto const less = [](int a, int b) { return a < b; };

    check_only_size(
        [&] {
            hpx::reduce(policy, v.begin(), v.end(), 0, hpx::large_task(plus))
                .get();
        },
        task_size::large);
    check_only_size(
        [&] {
            hpx::transform_reduce(
                policy, v.begin(), v.end(), 0, plus, hpx::large_task(identity))
                .get();
        },
        task_size::large);
    check_only_size(
        [&] {
            hpx::transform_reduce(policy, v.begin(), v.end(), v.begin(), 0,
                plus, hpx::large_task(plus))
                .get();
        },
        task_size::large);
    check_only_size(
        [&] {
            hpx::merge(policy, v.begin(), v.end(), v.begin(), v.end(),
                merged.begin(), hpx::large_task(less))
                .get();
        },
        task_size::large);

    // with variable chunk sizes the size is derived from the iterations of a
    // chunk as well
    check_only_size(
        [&] {
            hpx::reduce(
                policy.with(hpx::execution::experimental::guided_chunk_size()),
                v.begin(), v.end(), 0, hpx::medium_task(plus))
                .get();
        },
        task_size::medium);

    // The only worker runs all chunks in one task. A chunk of 100 iterations
    // of a nano function is small and 100 small chunks make a medium task.
    // Fewer iterations per chunk would make nano chunks and a small task;
    // counting all 10000 iterations for each chunk would make medium chunks
    // and a large task.
    std::vector<int> w(10000, 1);
    check_only_size(
        [&] {
            hpx::reduce(
                policy.with(
                    hpx::execution::experimental::static_chunk_size(100)),
                w.begin(), w.end(), 0, hpx::nano_task(plus))
                .get();
        },
        task_size::medium);

    // without a size, the worker tasks have none
    check_only_size(
        [&] { hpx::reduce(policy, v.begin(), v.end(), 0, plus).get(); },
        task_size::unknown);
    check_only_size(
        [&] {
            hpx::merge(policy, v.begin(), v.end(), v.begin(), v.end(),
                merged.begin(), less)
                .get();
        },
        task_size::unknown);

    // Builtin arithmetic operations on builtin types have the run time of the
    // bytes they read and write, at copy_bytes_per_ns (16 by default: a
    // nanosecond for 32 bytes): reducing an int reads 4 bytes (0.125 ns),
    // multiplying two ints reads 8 (0.25 ns), so 100 chunks of 100 iterations
    // of transform_reduce make a small task, not a medium one as for the nano
    // reduction above. So does reduce: the additions of ints may run in any order.
    using iterator = std::vector<float>::const_iterator;
    auto const by_100 =
        policy.with(hpx::execution::experimental::static_chunk_size(100));
    check_only_size(
        [&] {
            hpx::reduce(by_100, w.begin(), w.end(), 0, std::plus<>()).get();
        },
        task_size::small_);
    check_only_size(
        [&] {
            hpx::transform_reduce(by_100, w.begin(), w.end(), w.begin(), 0,
                std::plus<>(), std::multiplies<>())
                .get();
        },
        task_size::small_);
    check_only_size(
        [&] {
            hpx::transform_reduce(
                by_100, w.begin(), w.end(), 0, std::plus<>(), std::negate<>())
                .get();
        },
        task_size::small_);

    // floats have the same bytes, but each addition of the scalar loop waits
    // for the one before
    auto const by_200 =
        policy.with(hpx::execution::experimental::static_chunk_size(200));
    std::vector<float> const x(20000, 1.0f);
    std::vector<int> const y(20000, 1);
    check_only_size(
        [&] {
            hpx::reduce(by_200, x.begin(), x.end(), 0.0f, std::plus<>()).get();
        },
        reduce_of_20000_floats_size<hpx::identity, iterator>());
    check_only_size(
        [&] {
            hpx::transform_reduce(by_200, x.begin(), x.end(), x.begin(), 0.0f,
                std::plus<>(), std::multiplies<>())
                .get();
        },
        reduce_of_20000_floats_size<std::multiplies<>, iterator, iterator>());
    check_only_size(
        [&] {
            hpx::transform_reduce(by_200, x.begin(), x.end(), 0.0f,
                std::plus<>(), std::negate<>())
                .get();
        },
        reduce_of_20000_floats_size<std::negate<>, iterator>());

    // the type of the sum decides: adding ints to a float waits as well
    check_only_size(
        [&] {
            hpx::reduce(by_200, y.begin(), y.end(), 0.0f, std::plus<>()).get();
        },
        reduce_of_20000_floats_size<hpx::identity,
            std::vector<int>::iterator>());

    // a reduction HPX doesn't know runs the scalar loop
    check_only_size(
        [&] {
            hpx::transform_reduce(
                by_200, x.begin(), x.end(), x.begin(), 0.0f,
                [](float a, float b) { return a + b; }, std::multiplies<>())
                .get();
        },
        task_size::medium);

    // the 64 iterations of a merge with a builtin comparison, given or not
    // (see merge_of_64_ints_size)
    std::vector<int> const ints(64, 1);
    std::vector<int> merged_64(128);
    check_only_size(
        [&] {
            hpx::merge(policy, ints.begin(), ints.end(), ints.begin(),
                ints.end(), merged_64.begin(), std::less{})
                .get();
        },
        merge_of_64_ints_size<std::less<>>());
    check_only_size(
        [&] {
            hpx::merge(policy, ints.begin(), ints.end(), ints.begin(),
                ints.end(), merged_64.begin())
                .get();
        },
        merge_of_64_ints_size<hpx::parallel::detail::less>());

    // a projection hides the type the comparison is called with
    check_only_size(
        [&] {
            hpx::ranges::merge(
                policy, v, v, merged.begin(), std::less{}, identity, identity)
                .get();
        },
        task_size::unknown);

    // the transformations of transform are sized the same way
    std::vector<int> out(10000);
    check_only_size(
        [&] {
            hpx::transform(policy, v.begin(), v.end(), out.begin(),
                hpx::large_task(identity))
                .get();
        },
        task_size::large);
    check_only_size(
        [&] {
            hpx::transform(policy, v.begin(), v.end(), out.begin(), identity)
                .get();
        },
        task_size::unknown);
    check_only_size(
        [&] {
            hpx::transform(
                by_100, w.begin(), w.end(), out.begin(), std::negate<>())
                .get();
        },
        task_size::small_);
    check_only_size(
        [&] {
            hpx::transform(by_100, w.begin(), w.end(), w.begin(), out.begin(),
                std::plus<>())
                .get();
        },
        task_size::small_);
    check_only_size(
        [&] {
            hpx::ranges::transform(by_100, w, w, out.begin(), std::plus<>())
                .get();
        },
        task_size::small_);
    check_only_size(
        [&] {
            hpx::ranges::transform(
                policy, v, out.begin(), std::negate<>(), identity)
                .get();
        },
        task_size::unknown);

    // builtin operations on other types have no size
    std::vector<std::complex<double>> c(16, 1.0);
    check_only_size(
        [&] {
            hpx::reduce(policy, c.begin(), c.end(), std::complex<double>(),
                std::plus<>())
                .get();
        },
        task_size::unknown);
}

int hpx_main()
{
    test_algorithm_sizes();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return task_size_checks::run(hpx_main, argc, argv);
}
