//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_rotate.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <exception>
#include <stdexcept>
#include <string_view>
#include <vector>

struct throwing_value
{
    int value = 0;
    bool fail_on_assignment = false;

    throwing_value() = default;

    throwing_value(int value, bool fail_on_assignment)
      : value(value)
      , fail_on_assignment(fail_on_assignment)
    {
    }

    throwing_value(throwing_value const&) = default;

    throwing_value& operator=(throwing_value const& other)
    {
        if (fail_on_assignment && other.value == 3)
            throw std::runtime_error("expected first-copy failure");
        value = other.value;
        return *this;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value & fail_on_assignment;
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(throwing_value)

bool is_first_copy_error(std::exception_ptr error)
{
    try
    {
        std::rethrow_exception(error);
    }
    catch (hpx::exception_list const& errors)
    {
        if (errors.size() == 0)
            return false;
        for (auto const& nested : errors)
        {
            if (!is_first_copy_error(nested))
                return false;
        }
        return true;
    }
    catch (std::runtime_error const& exception)
    {
        return std::string_view(exception.what())
            .starts_with("expected first-copy failure");
    }
    catch (...)
    {
    }
    return false;
}

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

template <typename ExPolicy>
void test_rotate_copy(
    ExPolicy policy, std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> input(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> output(9, -1,
        hpx::explicit_container_layout(
            {5, 4}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = static_cast<int>(i + 1);
    }

    auto result = hpx::rotate_copy(policy, input.begin() + 1, input.begin() + 4,
        input.begin() + 7, output.begin() + 1);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(result.get() == output.begin() + 7);
    }
    else
    {
        HPX_TEST(result == output.begin() + 7);
    }

    int const expected[] = {-1, 5, 6, 7, 2, 3, 4, -1, -1};
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(output[i]), expected[i]);
    }
    for (std::size_t i = 0; i != input.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(input[i]), static_cast<int>(i + 1));
    }

    auto empty = hpx::rotate_copy(policy, input.begin() + 4, input.begin() + 4,
        input.begin() + 4, output.begin() + 4);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(empty.get() == output.begin() + 4);
    }
    else
    {
        HPX_TEST(empty == output.begin() + 4);
    }
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(output[i]), expected[i]);
    }
}

void test_rotate_copy_without_policy(
    std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> input(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<int> output(9, -1,
        hpx::explicit_container_layout(
            {5, 4}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = static_cast<int>(i + 1);
    }

    auto verify_case = [&](std::size_t first, std::size_t middle,
                           std::size_t last, std::vector<int> const& expected) {
        for (std::size_t i = 0; i != output.size(); ++i)
        {
            output[i] = -1;
        }

        auto result = hpx::rotate_copy(input.begin() + first,
            input.begin() + middle, input.begin() + last, output.begin() + 1);
        HPX_TEST(result == output.begin() + 1 + (last - first));

        for (std::size_t i = 0; i != output.size(); ++i)
        {
            HPX_TEST_EQ(static_cast<int>(output[i]), expected[i]);
        }
    };

    verify_case(1, 4, 7, {-1, 5, 6, 7, 2, 3, 4, -1, -1});
    verify_case(1, 1, 7, {-1, 2, 3, 4, 5, 6, 7, -1, -1});
    verify_case(1, 7, 7, {-1, 2, 3, 4, 5, 6, 7, -1, -1});
    verify_case(4, 4, 4, {-1, -1, -1, -1, -1, -1, -1, -1, -1});
}

void test_first_copy_error_reaches_future(
    std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<throwing_value> input(4,
        hpx::explicit_container_layout(
            {2, 2}, {localities.front(), localities.back()}));
    hpx::partitioned_vector<throwing_value> output(4, throwing_value{0, true},
        hpx::explicit_container_layout(
            {2, 2}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != input.size(); ++i)
    {
        input[i] = throwing_value{static_cast<int>(i + 1), false};
    }

    bool returned_future = false;
    bool future_failed = false;
    try
    {
        auto result =
            hpx::rotate_copy(hpx::execution::seq(hpx::execution::task),
                input.begin(), input.begin() + 2, input.end(), output.begin());
        returned_future = true;
        try
        {
            result.get();
        }
        catch (...)
        {
            future_failed = is_first_copy_error(std::current_exception());
        }
    }
    catch (...)
    {
        // A task policy must deliver the failure through its future.
    }
    HPX_TEST(returned_future);
    HPX_TEST(future_failed);
}

int main()
{
    auto const localities = hpx::find_all_localities();
    test_rotate_copy_without_policy(localities);
    test_rotate_copy(hpx::execution::seq, localities);
    test_rotate_copy(hpx::execution::par, localities);
    test_rotate_copy(hpx::execution::seq(hpx::execution::task), localities);
    test_rotate_copy(hpx::execution::par(hpx::execution::task), localities);
    test_first_copy_error_reaches_future(localities);

    return hpx::util::report_errors();
}
