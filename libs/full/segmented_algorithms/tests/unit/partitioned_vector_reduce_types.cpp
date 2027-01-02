//  Copyright (c) 2027 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::reduce without an operation, with an initial value that has another type
// than the elements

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
#include <hpx/modules/futures.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <type_traits>
#include <vector>

// The sum of items is not an item, and an item can't be converted to a sum.
struct item
{
    int value = 0;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value;
    }
};

struct item_sum
{
    int value = 0;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value;
    }
};

item_sum operator+(item const& lhs, item const& rhs)
{
    return item_sum{lhs.value + rhs.value};
}
item_sum operator+(item_sum const& lhs, item const& rhs)
{
    return item_sum{lhs.value + rhs.value};
}
item_sum operator+(item const& lhs, item_sum const& rhs)
{
    return item_sum{lhs.value + rhs.value};
}
item_sum operator+(item_sum const& lhs, item_sum const& rhs)
{
    return item_sum{lhs.value + rhs.value};
}

// The size of a sum is the number of its elements.
std::atomic<int> largest_sum(0);

int exchange_largest_sum()
{
    return largest_sum.exchange(0);
}
HPX_PLAIN_ACTION(exchange_largest_sum, exchange_largest_sum_action)

struct growing
{
    int size = 1;

    friend growing operator+(growing const& lhs, growing const& rhs)
    {
        growing const sum{lhs.size + rhs.size};
        int largest = largest_sum;
        while (largest < sum.size &&
            !largest_sum.compare_exchange_weak(largest, sum.size))
        {
        }
        return sum;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & size;
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(item)
HPX_REGISTER_PARTITIONED_VECTOR(growing)
#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(double)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

namespace {

    std::vector<hpx::id_type> localities;

    template <typename T>
    decltype(auto) get(T&& result)
    {
        if constexpr (hpx::traits::is_future_v<std::decay_t<T>>)
            return result.get();
        else
            return HPX_FORWARD(T, result);
    }

    // The type of the initial value is not the type of the elements.
    template <typename... Policy>
    void test_reduce_types(Policy const&... policy)
    {
        hpx::partitioned_vector<item> items(
            40, item{2}, hpx::container_layout(4, localities));
        HPX_TEST_EQ(
            get(hpx::reduce(policy..., items.begin(), items.end(), item_sum{1}))
                .value,
            81);

        hpx::partitioned_vector<int> ints(
            4, 2000000000, hpx::container_layout(4, localities));
        HPX_TEST_EQ(get(hpx::reduce(policy..., ints.begin(), ints.end(), 1LL)),
            8000000001LL);
    }

    // Without parallelism, the elements are added one after the other: the sum is
    // 0 after the first one and stays 0. It would stay -1 if the elements were
    // converted to int first.
    template <typename... Policy>
    void test_reduce_conversion(Policy const&... policy)
    {
        hpx::partitioned_vector<double> v(
            10, 0.75, hpx::container_layout(4, localities));
        HPX_TEST_EQ(get(hpx::reduce(policy..., v.begin(), v.end(), -1)), 0);
    }

    // If the types are the same, the other localities get only their own
    // elements, not the sum of the partitions before.
    template <typename... Policy>
    void test_reduce_growing(Policy const&... policy)
    {
        for (auto const& locality : localities)
            hpx::async<exchange_largest_sum_action>(locality).get();

        hpx::partitioned_vector<growing> v(
            40, growing{}, hpx::container_layout(4, localities));
        HPX_TEST_EQ(
            get(hpx::reduce(policy..., v.begin(), v.end(), growing{})).size,
            41);

        for (auto const& locality : localities)
        {
            int const largest =
                hpx::async<exchange_largest_sum_action>(locality).get();
            if (locality != hpx::find_here())
                HPX_TEST_LTE(largest, 10);
        }
    }
}    // namespace

int main()
{
    localities = hpx::find_all_localities();

    test_reduce_types();
    test_reduce_types(hpx::execution::seq);
    test_reduce_types(hpx::execution::par);
    test_reduce_types(hpx::execution::seq(hpx::execution::task));
    test_reduce_types(hpx::execution::par(hpx::execution::task));

    test_reduce_conversion();
    test_reduce_conversion(hpx::execution::seq);
    test_reduce_conversion(hpx::execution::seq(hpx::execution::task));

    test_reduce_growing();
    test_reduce_growing(hpx::execution::seq);
    test_reduce_growing(hpx::execution::par);
    test_reduce_growing(hpx::execution::seq(hpx::execution::task));

    localities.clear();
    return hpx::util::report_errors();
}
#endif
