//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The elements of the exception_list thrown by a parallel algorithm are the
// exceptions of the user's functions, not other exception_lists.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <functional>
#include <numeric>
#include <type_traits>
#include <vector>

namespace {

    constexpr std::size_t size = 20000;

    // (not a std::exception, an exception_list is a std::runtime_error)
    struct test_error
    {
    };

    struct thrower
    {
        template <typename... Ts>
        int operator()(Ts const&...) const
        {
            throw test_error{};
        }
    };

    // Throws for two small values only. The tasks sorting the smallest elements
    // compare those, partitioning the range before that doesn't.
    struct small_values_thrower
    {
        bool operator()(int lhs, int rhs) const
        {
            if (lhs < 64 && rhs < 64)
            {
                throw test_error{};
            }
            return lhs < rhs;
        }
    };

    // Throws for two sums of several elements only. The tasks add single
    // elements to their sums, combining the sums of the tasks doesn't.
    struct sums_thrower
    {
        int operator()(int lhs, int rhs) const
        {
            if (lhs > 1 && rhs > 1)
            {
                throw test_error{};
            }
            return lhs + rhs;
        }
    };

    // Throws for two extreme values only. Each task finds one of them,
    // combining the results of the tasks compares those.
    struct extreme_values_thrower
    {
        bool operator()(int lhs, int rhs) const
        {
            if (lhs == rhs)
            {
                throw test_error{};
            }
            return lhs < rhs;
        }
    };

    bool is_test_error(std::exception_ptr const& e)
    {
        try
        {
            std::rethrow_exception(e);
        }
        catch (test_error const&)
        {
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    template <typename Policy, typename F>
    void test(char const* name, Policy const& policy, F const& f)
    {
        std::vector<int> v(size);
        std::iota(v.begin(), v.end(), 0);
        std::vector<int> w(2 * size);

        bool passed = false;
        try
        {
            if constexpr (hpx::is_async_execution_policy_v<Policy>)
            {
                f(policy, v, w).get();
            }
            else
            {
                f(policy, v, w);
            }
        }
        catch (hpx::exception_list const& e)
        {
            passed = e.size() != 0 &&
                std::all_of(e.begin(), e.end(), &is_test_error);
        }
        catch (test_error const&)
        {
            // the exception is not in a list
            passed = false;
        }
        HPX_TEST_MSG(passed, name);
    }

    template <typename Policy>
    void test_algorithms(Policy const& policy)
    {
        test("for_each", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::for_each(p, v.begin(), v.end(), thrower{});
            });

        test("transform", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::transform(
                    p, v.begin(), v.end(), w.begin(), thrower{});
            });

        test("count_if", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::count_if(p, v.begin(), v.end(), thrower{});
            });

        test("find_if", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::find_if(p, v.begin(), v.end(), thrower{});
            });

        test("all_of", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::all_of(p, v.begin(), v.end(), thrower{});
            });

        test("reduce", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::reduce(p, v.begin(), v.end(), 0, thrower{});
            });

        test("transform_reduce", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::transform_reduce(
                    p, v.begin(), v.end(), 0, thrower{}, thrower{});
            });

        test("copy_if", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::copy_if(
                    p, v.begin(), v.end(), w.begin(), thrower{});
            });

        test("remove_if", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::remove_if(p, v.begin(), v.end(), thrower{});
            });

        test("unique", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::unique(p, v.begin(), v.end(), thrower{});
            });

        test("replace_if", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::replace_if(p, v.begin(), v.end(), thrower{}, 1);
            });

        test("generate", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::generate(p, v.begin(), v.end(), thrower{});
            });

        test("inclusive_scan", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::inclusive_scan(
                    p, v.begin(), v.end(), w.begin(), thrower{});
            });

        test("exclusive_scan", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::exclusive_scan(
                    p, v.begin(), v.end(), w.begin(), 0, thrower{});
            });

        test("sort", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::sort(p, v.begin(), v.end(), thrower{});
            });

        test("stable_sort", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::stable_sort(p, v.begin(), v.end(), thrower{});
            });

        test("merge", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::merge(p, v.begin(), v.end(), v.begin(), v.end(),
                    w.begin(), thrower{});
            });

        test("is_sorted", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::is_sorted(p, v.begin(), v.end(), thrower{});
            });

        test("is_partitioned", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::is_partitioned(p, v.begin(), v.end(), thrower{});
            });

        test("max_element", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::max_element(p, v.begin(), v.end(), thrower{});
            });

        test("adjacent_find", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::adjacent_find(p, v.begin(), v.end(), thrower{});
            });

        test("mismatch", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::mismatch(
                    p, v.begin(), v.end(), v.begin(), thrower{});
            });

        test("equal", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::equal(p, v.begin(), v.end(), v.begin(), thrower{});
            });

        test("partial_sort", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::partial_sort(
                    p, v.begin(), v.begin() + 1000, v.end(), thrower{});
            });

        // (fails in one of the tasks sorting the parts of the range)
        test("partial_sort, tasks", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                v.resize(10 * size);
                std::iota(v.rbegin(), v.rend(), 0);
                return hpx::partial_sort(
                    p, v.begin(), v.end(), v.end(), small_values_thrower{});
            });

        test("nth_element", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::nth_element(
                    p, v.begin(), v.begin() + 1000, v.end(), thrower{});
            });

        test("set_union", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::set_union(p, v.begin(), v.end(), v.begin(), v.end(),
                    w.begin(), thrower{});
            });

        test("includes", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::includes(
                    p, v.begin(), v.end(), v.begin(), v.end(), thrower{});
            });

        test("is_heap", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::is_heap(p, v.begin(), v.end(), thrower{});
            });

        test("partition", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::partition(p, v.begin(), v.end(), thrower{});
            });

        test("stable_partition", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::stable_partition(p, v.begin(), v.end(), thrower{});
            });

        test("partition_copy", policy,
            [](auto&& p, [[maybe_unused]] auto& v, [[maybe_unused]] auto& w) {
                return hpx::partition_copy(p, v.begin(), v.end(), w.begin(),
                    w.begin() + size, thrower{});
            });
    }

    // The tasks succeed, combining their results fails.
    template <typename Policy>
    void test_combining_results(Policy const& base_policy)
    {
        constexpr int chunk_size = 100;
        auto const policy = base_policy.with(
            hpx::execution::experimental::static_chunk_size(chunk_size));

        test("reduce, combining", policy, [](auto&& p, auto& v, auto&) {
            std::fill(v.begin(), v.end(), 1);
            return hpx::reduce(p, v.begin(), v.end(), 1, sums_thrower{});
        });

        test("transform_reduce, combining", policy,
            [](auto&& p, auto& v, auto&) {
                std::fill(v.begin(), v.end(), 1);
                return hpx::transform_reduce(
                    p, v.begin(), v.end(), 1, sums_thrower{}, std::identity{});
            });

        // each chunk has the same smallest element
        auto const fill_min = [](auto& v) {
            for (std::size_t i = 0; i != v.size(); i += chunk_size)
            {
                v[i] = -1;
            }
        };
        test("min_element, combining", policy, [&](auto&& p, auto& v, auto&) {
            fill_min(v);
            return hpx::min_element(
                p, v.begin(), v.end(), extreme_values_thrower{});
        });

        test(
            "minmax_element, combining", policy, [&](auto&& p, auto& v, auto&) {
                fill_min(v);
                return hpx::minmax_element(
                    p, v.begin(), v.end(), extreme_values_thrower{});
            });

        // each chunk has the same largest element
        test("max_element, combining", policy, [](auto&& p, auto& v, auto&) {
            for (std::size_t i = 0; i != v.size(); i += chunk_size)
            {
                v[i] = static_cast<int>(size);
            }
            return hpx::max_element(
                p, v.begin(), v.end(), extreme_values_thrower{});
        });
    }

    // The first elements run while the size of the chunks is measured, before
    // any task is started.
    template <typename Parameters>
    void test_measuring_chunk_size(Parameters const& params)
    {
        auto const policy =
            hpx::execution::par(hpx::execution::task).with(params);

        test("reduce, measuring", policy, [](auto&& p, auto& v, auto&) {
            return hpx::reduce(p, v.begin(), v.end(), 0, thrower{});
        });

        test("count_if, measuring", policy, [](auto&& p, auto& v, auto&) {
            return hpx::count_if(p, v.begin(), v.end(), thrower{});
        });

        test("find_if, measuring", policy, [](auto&& p, auto& v, auto&) {
            return hpx::find_if(p, v.begin(), v.end(), thrower{});
        });

        test("mismatch, measuring", policy, [](auto&& p, auto& v, auto& w) {
            return hpx::mismatch(
                p, v.begin(), v.end(), w.begin(), w.end(), thrower{});
        });
    }

    template <typename Executor>
    void test_executor(Executor const& exec)
    {
        test_algorithms(hpx::execution::par.on(exec));
        test_algorithms(hpx::execution::par(hpx::execution::task).on(exec));

        test_combining_results(hpx::execution::par.on(exec));
        test_combining_results(
            hpx::execution::par(hpx::execution::task).on(exec));
    }
}    // namespace

int hpx_main()
{
    test_executor(hpx::execution::parallel_executor());
    test_executor(
        hpx::execution::experimental::shared_suspending_fork_join_executor());

    // auto_chunk_size runs the first elements through the executor, which may
    // put the exception into a list already, persistent_auto_chunk_size calls
    // the function directly
    test_measuring_chunk_size(hpx::execution::experimental::auto_chunk_size());
    test_measuring_chunk_size(
        hpx::execution::experimental::persistent_auto_chunk_size());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
