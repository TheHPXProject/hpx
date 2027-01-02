//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <new>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#include <stdexcept>

struct odd
{
    bool operator()(int value) const
    {
        return value % 2 != 0;
    }
};

struct on_owner
{
    hpx::id_type id;

    bool operator()(int) const
    {
        return hpx::find_here() == id;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & id;
    }
};

struct fail_on_three
{
    bool operator()(int value) const
    {
        if (value == 3)
            throw std::runtime_error("copy_if predicate");
        return true;
    }
};

// A different process owns the input. Only copies on the initiating
// locality fail, after the predicate and the return transfer have succeeded.
struct copy_failure_value
{
    enum class failure
    {
        none,
        ordinary,
        allocation
    };
    static inline std::atomic<failure> mode{failure::none};

    copy_failure_value() = default;
    copy_failure_value(copy_failure_value const&)
    {
        switch (mode.load())
        {
        case failure::ordinary:
            throw std::runtime_error("copy on initiator");
        case failure::allocation:
            throw std::bad_alloc();
        case failure::none:
            break;
        }
    }
    copy_failure_value(copy_failure_value&&) = default;
    copy_failure_value& operator=(copy_failure_value const&) = default;
    copy_failure_value& operator=(copy_failure_value&&) = default;

    operator int() const
    {
        return 1;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(copy_failure_value)

void test_initiator_copy_failure(hpx::id_type const& owner)
{
    hpx::partitioned_vector<copy_failure_value> input(
        3, hpx::explicit_container_layout({3}, {owner}));
    hpx::partitioned_vector<int> output(
        3, 0, hpx::explicit_container_layout({1, 2}, {owner, owner}));
    using failure = copy_failure_value::failure;
    copy_failure_value::mode = failure::ordinary;
    bool caught = false;
    auto future = hpx::copy_if(hpx::execution::par(hpx::execution::task),
        input.cbegin(), input.cend(), output.begin(), odd{});
    try
    {
        future.get();
    }
    catch (hpx::exception_list const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    copy_failure_value::mode = failure::allocation;
    caught = false;
    try
    {
        hpx::copy_if(input.cbegin(), input.cend(), output.begin(), odd{});
    }
    catch (std::bad_alloc const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    copy_failure_value::mode = failure::none;
}

int main()
{
    auto const localities = hpx::find_all_localities();
    auto const a = localities.front();
    auto const b = localities.back();
    hpx::partitioned_vector<int> input(
        12, hpx::explicit_container_layout({4, 1, 7}, {a, b, b}));
    hpx::partitioned_vector<int> output(
        12, -1, hpx::explicit_container_layout({3, 5, 4}, {b, a, b}));
    for (std::size_t i = 0; i != input.size(); ++i)
        input[i] = static_cast<int>(i);

    auto const first = input.cbegin() + 1;
    auto const last = input.cend() - 1;
    auto const dest = output.begin() + 2;
    auto result = hpx::copy_if(
        hpx::execution::par(hpx::execution::task), first, last, dest, odd{})
                      .get();
    HPX_TEST(result == dest + 5);
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        int const expected = i >= 2 && i < 7 ? static_cast<int>(2 * i) - 3 : -1;
        HPX_TEST_EQ(static_cast<int>(output[i]), expected);
    }

    HPX_TEST(hpx::copy_if(first, first, output.end(), odd{}) == output.end());
    HPX_TEST(hpx::copy_if(hpx::execution::seq, input.cbegin(), first,
                 output.end(), odd{}) == output.end());

    auto const tail = hpx::copy_if(input.cend() - 2, input.cend(), dest, odd{});
    HPX_TEST(tail == dest + 1);
    HPX_TEST_EQ(static_cast<int>(*dest), 11);
    auto seq_task = hpx::copy_if(hpx::execution::seq(hpx::execution::task),
        input.cbegin(), input.cbegin() + 4, dest, odd{});
    HPX_TEST(seq_task.get() == dest + 2);
    HPX_TEST_EQ(static_cast<int>(*dest), 1);
    HPX_TEST_EQ(static_cast<int>(*(dest + 1)), 3);

    auto const owner_result = hpx::copy_if(hpx::execution::par, input.cbegin(),
        input.cend(), output.begin(), on_owner{b});
    auto const skipped = a == b ? 0 : 4;
    HPX_TEST(owner_result == output.end() - skipped);
    for (int i = skipped; i != 12; ++i)
        HPX_TEST_EQ(static_cast<int>(output[i - skipped]), i);

#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    auto check_std_policy = [&](auto const& policy) {
        auto const pos = hpx::copy_if(
            policy, input.cbegin(), input.cend(), output.begin(), on_owner{b});
        HPX_TEST(pos == output.end() - skipped);
    };
    check_std_policy(std::execution::seq);
    check_std_policy(std::execution::par);
    check_std_policy(std::execution::par_unseq);
#if defined(HPX_HAVE_CXX20_STD_EXECUTION_POLICES)
    check_std_policy(std::execution::unseq);
#endif
#endif

    if (a != b)
        test_initiator_copy_failure(b);

    // More source partitions than a single window; two output elements
    // at the end must remain untouched.
    hpx::partitioned_vector<int> many(
        24, 1, hpx::container_layout(12, localities));
    hpx::partitioned_vector<int> dense(
        26, -1, hpx::container_layout(5, localities));
    auto const end = hpx::copy_if(
        hpx::execution::par, many.cbegin(), many.cend(), dense.begin(), odd{});
    HPX_TEST(end == dense.begin() + 24);
    for (std::size_t i = 0; i != dense.size(); ++i)
        HPX_TEST_EQ(static_cast<int>(dense[i]), i < 24 ? 1 : -1);

    bool caught = false;
    auto failure = hpx::copy_if(hpx::execution::par(hpx::execution::task),
        first, last, dest, fail_on_three{});
    try
    {
        failure.get();
    }
    catch (hpx::exception_list const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    return hpx::util::report_errors();
}
