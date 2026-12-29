//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/functional.hpp>
#include <hpx/modules/executors.hpp>

#include <functional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    // calls f with the policy; partition and stable_partition call
    // async_execute, which fork_join_executor doesn't provide
    template <typename Policy, typename F>
    void run_async(std::string const& name, Policy const& policy, F const& f)
    {
        using executor_type = std::decay_t<decltype(policy.executor())>;
        if constexpr (std::is_same_v<executor_type, ex::fork_join_executor>)
        {
            throw std::invalid_argument(
                name + " doesn't run on fork_join_executor");
        }
        else
        {
            f(policy);
        }
    }

    std::vector<loop> partition_loops()
    {
        return {make_loop("partition_copy_coin",
                    {.by_default = true, .reads = input::coin},
                    [](auto const& policy, data& d) {
                        auto const ends =
                            hpx::partition_copy(policy, d.coin.begin(),
                                d.coin.end(), d.c.begin(), d.rest.begin(),
                                hpx::bind_back(std::equal_to<>(), 1.0));
                        bool const volatile all = ends.first == d.c.end();
                        (void) all;
                    }),
            make_loop("partition_coin",
                {.reads = input::coin, .changes_input = true},
                [](auto const& policy, data& d) {
                    run_async("partition_coin", policy, [&](auto const& p) {
                        bool const volatile end =
                            hpx::partition(p, d.coin.begin(), d.coin.end(),
                                hpx::bind_back(std::equal_to<>(), 1.0)) ==
                            d.coin.end();
                        (void) end;
                    });
                }),
            make_loop("stable_partition_coin",
                {.reads = input::coin, .changes_input = true},
                [](auto const& policy, data& d) {
                    run_async(
                        "stable_partition_coin", policy, [&](auto const& p) {
                            bool const volatile end =
                                hpx::stable_partition(p, d.coin.begin(),
                                    d.coin.end(),
                                    hpx::bind_back(std::equal_to<>(), 1.0)) ==
                                d.coin.end();
                            (void) end;
                        });
                }),
            make_loop("is_partitioned", {},
                [](auto const& policy, data& d) {
                    // every element satisfies the predicate: runs to the end
                    bool const volatile partitioned =
                        hpx::is_partitioned(policy, d.a.begin(), d.a.end(),
                            hpx::bind_back(std::greater_equal<>(), 0.0));
                    (void) partitioned;
                }),
            make_loop(
                "is_partitioned_scalar", {}, [](auto const& policy, data& d) {
                    // the same with a lambda, which keeps the element-wise loop
                    bool const volatile partitioned =
                        hpx::is_partitioned(policy, d.a.begin(), d.a.end(),
                            [](double x) { return x >= 0.0; });
                    (void) partitioned;
                })};
    }
}    // namespace single_loop
