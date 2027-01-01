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
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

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

HPX_REGISTER_PARTITIONED_VECTOR(item)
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

    localities.clear();
    return hpx::util::report_errors();
}
#endif
