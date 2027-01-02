//  Copyright (c) 2027 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Segmented algorithms with the policies of the standard library, and with
// policies that have an executor or a scheduler

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif

// the number of operations on elements that ran on this locality
std::atomic<std::size_t> operations(0);

std::size_t exchange_operations()
{
    return operations.exchange(0);
}
HPX_PLAIN_ACTION(exchange_operations, exchange_operations_action)

struct element
{
    int value = 0;

    friend bool operator==(element const& lhs, element const& rhs)
    {
        ++operations;
        return lhs.value == rhs.value;
    }
    friend bool operator<(element const& lhs, element const& rhs)
    {
        ++operations;
        return lhs.value < rhs.value;
    }
    friend element operator+(element const& lhs, element const& rhs)
    {
        ++operations;
        return element{lhs.value + rhs.value};
    }
    friend element operator-(element const& lhs, element const& rhs)
    {
        ++operations;
        return element{lhs.value - rhs.value};
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value;
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(element)

// the number of tasks started by test_executor on this locality
std::atomic<std::size_t> tasks(0);

struct test_executor : hpx::execution::parallel_executor
{
    // needed to use it with seq
    using execution_category = hpx::execution::sequenced_execution_tag;

    template <typename F, typename... Ts>
    decltype(auto) async_execute(F&& f, Ts&&... ts) const
    {
        ++tasks;
        return hpx::execution::parallel_executor::async_execute(
            HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

namespace hpx::execution::experimental {

    template <>
    struct is_one_way_executor<test_executor> : std::true_type
    {
    };

    template <>
    struct is_two_way_executor<test_executor> : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

namespace {

    constexpr int size = 40;

    std::vector<hpx::id_type> localities;

    template <typename T>
    decltype(auto) get(T&& result)
    {
        if constexpr (hpx::traits::is_future_v<std::decay_t<T>>)
            return result.get();
        else
            return HPX_FORWARD(T, result);
    }

    // Returns the result of f, which runs either on all localities or only on
    // this one.
    template <typename F>
    auto run(std::string const& name, bool segmented, F&& f)
    {
        for (auto const& locality : localities)
            hpx::async<exchange_operations_action>(locality).get();

        auto result = get(f());

        for (auto const& locality : localities)
        {
            bool const used =
                hpx::async<exchange_operations_action>(locality).get() != 0;
            HPX_TEST_MSG(used == (segmented || locality == hpx::find_here()),
                name + " doesn't run on the expected localities");
        }
        return result;
    }

    template <typename Policy>
    void test_algorithms(
        std::string const& name, bool segmented, Policy const& policy)
    {
        hpx::partitioned_vector<element> v(
            size, hpx::container_layout(localities));
        hpx::partitioned_vector<element> dest(
            size, hpx::container_layout(localities));
        for (int i = 0; i != size; ++i)
            v.set_value(hpx::launch::sync, i, element{i + 1});

        auto const first = v.begin();
        auto const last = v.end();

        HPX_TEST(run("adjacent_find, " + name, segmented, [&] {
            return hpx::adjacent_find(policy, first, last);
        }) == last);
        HPX_TEST(run("min_element, " + name, segmented, [&] {
            return hpx::min_element(policy, first, last);
        }) == first);
        HPX_TEST(run("max_element, " + name, segmented, [&] {
            return hpx::max_element(policy, first, last);
        }) == last - 1);

        auto const minmax = run("minmax_element, " + name, segmented,
            [&] { return hpx::minmax_element(policy, first, last); });
        HPX_TEST(minmax.min == first);
        HPX_TEST(minmax.max == last - 1);

        HPX_TEST_EQ(run("reduce, " + name, segmented,
                        [&] { return hpx::reduce(policy, first, last); })
                        .value,
            size * (size + 1) / 2);

        HPX_TEST(run("adjacent_difference, " + name, segmented, [&] {
            return hpx::adjacent_difference(policy, first, last, dest.begin());
        }) == dest.end());
        for (int i = 0; i != size; ++i)
            HPX_TEST_EQ(dest.get_value(hpx::launch::sync, i).value, 1);
    }

    // The task that runs the algorithm has to be started by the executor.
    void test_task_executor()
    {
        auto const policy =
            hpx::execution::seq(hpx::execution::task).on(test_executor());

        hpx::partitioned_vector<element> v(
            size, element{1}, hpx::container_layout(localities));
        hpx::partitioned_vector<element> dest(
            size, hpx::container_layout(localities));

        auto const count = [](std::string const& name, auto&& f) {
            tasks = 0;
            f().get();
            HPX_TEST_MSG(tasks == 1, name + " doesn't use the executor");
        };
        count("adjacent_find",
            [&] { return hpx::adjacent_find(policy, v.begin(), v.end()); });
        count("min_element",
            [&] { return hpx::min_element(policy, v.begin(), v.end()); });
        count("max_element",
            [&] { return hpx::max_element(policy, v.begin(), v.end()); });
        count("minmax_element",
            [&] { return hpx::minmax_element(policy, v.begin(), v.end()); });
        count(
            "reduce", [&] { return hpx::reduce(policy, v.begin(), v.end()); });
        count("adjacent_difference", [&] {
            return hpx::adjacent_difference(
                policy, v.begin(), v.end(), dest.begin());
        });
    }
}    // namespace

int main()
{
    localities = hpx::find_all_localities();

#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    test_algorithms("std::seq", true, std::execution::seq);
    test_algorithms("std::par", true, std::execution::par);
    test_algorithms("std::par_unseq", true, std::execution::par_unseq);
#if defined(HPX_HAVE_CXX20_STD_EXECUTION_POLICES)
    test_algorithms("std::unseq", true, std::execution::unseq);
#endif
#endif

    test_task_executor();

    // the scheduler can refer to a thread pool of this locality
    namespace ex = hpx::execution::experimental;
    ex::thread_pool_scheduler const scheduler;
    test_algorithms("scheduler_executor", false,
        hpx::execution::par.on(ex::scheduler_executor(scheduler)));

    localities.clear();
    return hpx::util::report_errors();
}
#endif
