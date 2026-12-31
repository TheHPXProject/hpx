//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Exceptions thrown by the operations given to a parallel segmented scan must
// reach the caller.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_scan.hpp>
#include <hpx/include/parallel_transform_scan.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <exception>
#include <functional>
#include <stdexcept>
#include <string>

// throws if both arguments are the same
struct throwing_op
{
    int operator()(int lhs, int rhs) const
    {
        if (lhs == rhs)
            throw std::runtime_error("operation failed");
        return lhs + rhs;
    }
};

struct throwing_conv
{
    int operator()(int) const
    {
        throw std::runtime_error("conversion failed");
    }
};

///////////////////////////////////////////////////////////////////////////////
// The number of reported exceptions is checked if num_exceptions is not zero.
template <typename Scan>
void test_throws(
    std::string const& name, Scan&& scan, std::size_t num_exceptions = 0)
{
    bool caught = false;
    try
    {
        auto result = scan();
        if constexpr (hpx::traits::is_future_v<decltype(result)>)
            result.get();
    }
    catch (hpx::exception_list const& e)
    {
        caught = true;
        if (num_exceptions != 0)
            HPX_TEST_EQ_MSG(e.size(), num_exceptions, name);
    }
    catch (std::exception const&)
    {
        caught = num_exceptions == 0;
    }
    HPX_TEST_MSG(caught, name);
}

template <typename ExPolicy>
void test_exceptions(std::string const& policy_name, ExPolicy const& policy)
{
    auto const localities = hpx::find_all_localities();

    // With one element per segment inclusive_scan applies the operation only
    // while combining the results of the segments.
    for (std::size_t size : {4, 13})
    {
        hpx::partitioned_vector<int> in(
            size, 1, hpx::container_layout(4, localities));

        // The failure to combine the results of two segments must be reported
        // once, not again for each of the following segments.
        std::size_t const num_exceptions = size == 4 ? 1 : 0;

        // input and output are partitioned the same or differently
        for (std::size_t partitions : {4, 2})
        {
            hpx::partitioned_vector<int> out(
                size, hpx::container_layout(partitions, localities));

            std::string const name = policy_name + ", " + std::to_string(size) +
                " elements, " + std::to_string(partitions) +
                " output partitions";

            test_throws(
                "inclusive_scan, " + name,
                [&] {
                    return hpx::inclusive_scan(policy, in.begin(), in.end(),
                        out.begin(), throwing_op{}, 1);
                },
                num_exceptions);
            test_throws(
                "inclusive_scan without init, " + name,
                [&] {
                    return hpx::inclusive_scan(policy, in.begin(), in.end(),
                        out.begin(), throwing_op{});
                },
                num_exceptions);
            test_throws("exclusive_scan, " + name, [&] {
                return hpx::exclusive_scan(policy, in.begin(), in.end(),
                    out.begin(), 1, throwing_op{});
            });
            test_throws("transform_inclusive_scan, " + name, [&] {
                return hpx::transform_inclusive_scan(policy, in.begin(),
                    in.end(), out.begin(), std::plus<int>{}, throwing_conv{},
                    1);
            });
            test_throws("transform_inclusive_scan without init, " + name, [&] {
                return hpx::transform_inclusive_scan(policy, in.begin(),
                    in.end(), out.begin(), std::plus<int>{}, throwing_conv{});
            });
            test_throws("transform_exclusive_scan, " + name, [&] {
                return hpx::transform_exclusive_scan(policy, in.begin(),
                    in.end(), out.begin(), 1, std::plus<int>{},
                    throwing_conv{});
            });
        }
    }
}

// The scans of the segments and the computation of their initial values succeed,
// only writing the results of the first segment fails.
template <typename ExPolicy>
void test_exception_while_writing(
    std::string const& policy_name, ExPolicy const& policy)
{
    auto const localities = hpx::find_all_localities();

    // The elements of each segment are 1 and 2. The operation is applied to equal
    // arguments only when the initial value is combined with the first element.
    hpx::partitioned_vector<int> in(8, 1, hpx::container_layout(4, localities));
    for (std::size_t i = 1; i < in.size(); i += 2)
        in.set_value(hpx::launch::sync, i, 2);

    // input and output are partitioned the same or differently
    for (std::size_t partitions : {4, 2})
    {
        hpx::partitioned_vector<int> out(
            8, hpx::container_layout(partitions, localities));

        test_throws("inclusive_scan, exception while writing, " + policy_name +
                ", " + std::to_string(partitions) + " output partitions",
            [&] {
                return hpx::inclusive_scan(policy, in.begin(), in.end(),
                    out.begin(), throwing_op{}, 1);
            });
    }
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    using namespace hpx::execution;

    test_exceptions("par", par);
    test_exceptions("par(task)", par(task));

    test_exception_while_writing("par", par);
    test_exception_while_writing("par(task)", par(task));

    return hpx::util::report_errors();
}
#endif
