//  Copyright (c) 2027 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The segmented algorithms have to be used as well if the optional function is
// left out. The results of the generic ones are the same, but these access
// each element remotely and run everything on the calling locality.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

// the number of operations on elements that ran on this locality
std::atomic<std::size_t> operations(0);

std::size_t exchange_operations()
{
    return operations.exchange(0);
}
HPX_PLAIN_ACTION(exchange_operations, exchange_operations_action)

// operations on this value throw, no result has it
constexpr int invalid = (std::numeric_limits<int>::min)();

struct element
{
    int value = 0;

    static void count_operation(element const& lhs, element const& rhs)
    {
        ++operations;
        if (lhs.value == invalid || rhs.value == invalid)
            throw std::runtime_error("expected");
    }

    friend bool operator==(element const& lhs, element const& rhs)
    {
        count_operation(lhs, rhs);
        return lhs.value == rhs.value;
    }
    friend bool operator<(element const& lhs, element const& rhs)
    {
        count_operation(lhs, rhs);
        return lhs.value < rhs.value;
    }
    friend element operator+(element const& lhs, element const& rhs)
    {
        count_operation(lhs, rhs);
        return element{lhs.value + rhs.value};
    }
    friend element operator-(element const& lhs, element const& rhs)
    {
        count_operation(lhs, rhs);
        return element{lhs.value - rhs.value};
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value;
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(element)

namespace {

    constexpr std::size_t size = 403;

    std::vector<hpx::id_type> localities;

    template <typename T>
    decltype(auto) get(T&& result)
    {
        if constexpr (hpx::traits::is_future_v<std::decay_t<T>>)
            return result.get();
        else
            return HPX_FORWARD(T, result);
    }

    // Returns the result of f, which has to use all localities.
    template <typename F>
    auto run(std::string const& name, F&& f)
    {
        for (auto const& locality : localities)
            hpx::async<exchange_operations_action>(locality).get();

        auto result = get(f());

        for (auto const& locality : localities)
        {
            auto const count =
                hpx::async<exchange_operations_action>(locality).get();
            HPX_TEST_MSG(count != 0, name + " doesn't use all localities");
        }
        return result;
    }

    std::vector<element> collect(hpx::partitioned_vector<element> const& v)
    {
        std::vector<element> result;
        for (std::size_t i = 0; i != v.get_partition_sizes().size(); ++i)
        {
            auto const values = v.get_values(i).get();
            result.insert(result.end(), values.begin(), values.end());
        }
        return result;
    }

    void assign(
        hpx::partitioned_vector<element>& v, std::vector<element> const& values)
    {
        auto next = values.begin();
        std::size_t part = 0;
        for (std::size_t const count : v.get_partition_sizes())
        {
            auto const last =
                std::next(next, static_cast<std::ptrdiff_t>(count));
            v.set_values(part++, std::vector<std::size_t>(),
                 std::vector<element>(next, last))
                .get();
            next = last;
        }
    }

    // the policy is empty for the overloads without one
    template <typename... Policy>
    void test_algorithms(std::string const& name,
        std::vector<element> const& values, Policy const&... policy)
    {
        auto const layout = hpx::container_layout(localities);
        hpx::partitioned_vector<element> v(size, layout);
        hpx::partitioned_vector<element> dest(size, layout);

        assign(v, values);

        auto const first = v.begin();
        auto const last = v.end();

        // there are no equal neighbors, so that all elements are used
        HPX_TEST(run("adjacent_find, " + name, [&] {
            return hpx::adjacent_find(policy..., first, last);
        }) == last);

        auto const min = std::min_element(values.begin(), values.end());
        HPX_TEST_EQ(
            run("min_element, " + name,
                [&] { return hpx::min_element(policy..., first, last); }) -
                first,
            min - values.begin());

        auto const max = std::max_element(values.begin(), values.end());
        HPX_TEST_EQ(
            run("max_element, " + name,
                [&] { return hpx::max_element(policy..., first, last); }) -
                first,
            max - values.begin());

        auto const minmax = std::minmax_element(values.begin(), values.end());
        auto const result = run("minmax_element, " + name,
            [&] { return hpx::minmax_element(policy..., first, last); });
        HPX_TEST_EQ(result.min - first, minmax.first - values.begin());
        HPX_TEST_EQ(result.max - first, minmax.second - values.begin());

        element const sum =
            std::accumulate(values.begin(), values.end(), element());
        HPX_TEST_EQ(run("reduce, " + name,
                        [&] { return hpx::reduce(policy..., first, last); })
                        .value,
            sum.value);
        HPX_TEST_EQ(run("reduce with an initial value, " + name,
                        [&] {
                            return hpx::reduce(
                                policy..., first, last, element{42});
                        })
                        .value,
            sum.value + 42);

        std::vector<element> expected(size);
        std::adjacent_difference(
            values.begin(), values.end(), expected.begin());
        HPX_TEST(run("adjacent_difference, " + name, [&] {
            return hpx::adjacent_difference(
                policy..., first, last, dest.begin());
        }) == dest.end());
        HPX_TEST(collect(dest) == expected);

        // in place, which runs sequentially on the calling locality
        HPX_TEST(get(hpx::adjacent_difference(
                     policy..., first, last, v.begin())) == last);
        HPX_TEST(collect(v) == expected);
    }

    // Exceptions have to be reported by the future if there is one, not by the
    // call.
    template <typename F>
    void test_exception(std::string const& name, F&& f)
    {
        bool returned = false;
        bool caught = false;
        try
        {
            auto result = f();
            returned = true;
            get(HPX_MOVE(result));
        }
        catch (hpx::exception_list const&)
        {
            caught = true;
        }
        catch (...)
        {
            HPX_TEST_MSG(false, name + " threw an unexpected exception");
        }
        if constexpr (hpx::traits::is_future_v<std::invoke_result_t<F&>>)
        {
            HPX_TEST_MSG(
                returned, name + " threw instead of returning a future");
        }
        HPX_TEST_MSG(caught, name + " didn't report the exception");
    }

    template <typename Policy>
    void test_exceptions(std::string const& name, std::vector<element> values,
        Policy const& policy)
    {
        auto const layout = hpx::container_layout(localities);
        hpx::partitioned_vector<element> v(size, layout);
        hpx::partitioned_vector<element> dest(size, layout);

        values[size - 10].value = invalid;
        assign(v, values);

        auto const first = v.begin();
        auto const last = v.end();

        test_exception("adjacent_find, " + name,
            [&] { return hpx::adjacent_find(policy, first, last); });
        test_exception("min_element, " + name,
            [&] { return hpx::min_element(policy, first, last); });
        test_exception("max_element, " + name,
            [&] { return hpx::max_element(policy, first, last); });
        test_exception("minmax_element, " + name,
            [&] { return hpx::minmax_element(policy, first, last); });
        test_exception("reduce, " + name,
            [&] { return hpx::reduce(policy, first, last); });
        test_exception("adjacent_difference, " + name, [&] {
            return hpx::adjacent_difference(policy, first, last, dest.begin());
        });
        test_exception("adjacent_difference in place, " + name, [&] {
            return hpx::adjacent_difference(policy, first, last, v.begin());
        });
    }

    // The elements are on both sides of a boundary between two partitions. The
    // calling locality combines them, so that it runs the operation that throws.
    template <typename... Policy>
    void test_boundary_exceptions(
        std::string const& name, Policy const&... policy)
    {
        std::vector<element> values(40);
        for (int i = 0; i != 40; ++i)
            values[i].value = i;
        values[20].value = invalid;

        hpx::partitioned_vector<element> v(
            values.size(), hpx::container_layout(4, localities));
        hpx::partitioned_vector<element> dest(
            values.size(), hpx::container_layout(4, localities));
        assign(v, values);

        auto const first = v.begin() + 19;
        auto const last = v.begin() + 21;

        test_exception("adjacent_find at a boundary, " + name,
            [&] { return hpx::adjacent_find(policy..., first, last); });
        test_exception("min_element at a boundary, " + name,
            [&] { return hpx::min_element(policy..., first, last); });
        test_exception("max_element at a boundary, " + name,
            [&] { return hpx::max_element(policy..., first, last); });
        test_exception("minmax_element at a boundary, " + name,
            [&] { return hpx::minmax_element(policy..., first, last); });
        test_exception("reduce at a boundary, " + name,
            [&] { return hpx::reduce(policy..., first, last); });
        test_exception("adjacent_difference at a boundary, " + name, [&] {
            return hpx::adjacent_difference(
                policy..., first, last, dest.begin() + 19);
        });
    }
}    // namespace

int main()
{
    localities = hpx::find_all_localities();

    unsigned int const seed = std::random_device{}();
    std::cout << "using seed: " << seed << std::endl;
    std::mt19937 gen(seed);
    std::uniform_int_distribution<int> dist(1, 100);

    // neighbors are never equal
    std::vector<element> values(size);
    for (std::size_t i = 0; i != size; ++i)
        values[i].value = 2 * dist(gen) + static_cast<int>(i % 2);

    test_algorithms("no policy", values);
    test_algorithms("seq", values, hpx::execution::seq);
    test_algorithms("par", values, hpx::execution::par);
    test_algorithms(
        "seq(task)", values, hpx::execution::seq(hpx::execution::task));
    test_algorithms(
        "par(task)", values, hpx::execution::par(hpx::execution::task));

    test_exceptions(
        "seq(task)", values, hpx::execution::seq(hpx::execution::task));
    test_exceptions(
        "par(task)", values, hpx::execution::par(hpx::execution::task));

    test_boundary_exceptions("no policy");
    test_boundary_exceptions("seq", hpx::execution::seq);
    test_boundary_exceptions("par", hpx::execution::par);
    test_boundary_exceptions(
        "seq(task)", hpx::execution::seq(hpx::execution::task));
    test_boundary_exceptions(
        "par(task)", hpx::execution::par(hpx::execution::task));

    localities.clear();
    return hpx::util::report_errors();
}
#endif
