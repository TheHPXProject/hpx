//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/assert.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

namespace {

    std::string recorded_expr;
    std::string recorded_msg;
    std::string recorded_function;
    int recorded_failures = 0;

    void record_assertion(hpx::source_location const& loc, char const* expr,
        std::string const& msg)
    {
        recorded_expr = expr;
        recorded_msg = msg;
        recorded_function = loc.function_name();
        ++recorded_failures;
    }

    [[maybe_unused]] void expect_recorded(char const* expr, char const* msg)
    {
        HPX_TEST_EQ(recorded_expr, std::string(expr));
        HPX_TEST_EQ(recorded_msg, std::string(msg));
    }
}    // namespace

int main()
{
    hpx::assertion::set_assertion_handler(&record_assertion);

#if defined(HPX_DEBUG)
    int calls = 0;
    auto next = [&calls] { return ++calls; };

    HPX_ASSERT_EQ(next(), 1);
    HPX_ASSERT_NEQ(next(), 0);
    HPX_ASSERT_LT(next(), 4);
    HPX_ASSERT_LTE(next(), 4);
    HPX_ASSERT_GT(next(), 4);
    HPX_ASSERT_GTE(next(), 6);
    HPX_TEST_EQ(calls, 6);
    HPX_TEST_EQ(recorded_failures, 0);

    int const lhs = 2;
    int const rhs = 3;

    HPX_ASSERT_EQ(lhs, rhs);
    HPX_TEST_EQ(recorded_failures, 1);
    expect_recorded("lhs == rhs", "'2' vs. '3'");

    HPX_ASSERT_NEQ(lhs, lhs);
    HPX_TEST_EQ(recorded_failures, 2);
    expect_recorded("lhs != lhs", "'2' vs. '2'");

    HPX_ASSERT_LT(rhs, lhs);
    HPX_TEST_EQ(recorded_failures, 3);
    expect_recorded("rhs < lhs", "'3' vs. '2'");

    HPX_ASSERT_LTE(rhs, lhs);
    HPX_TEST_EQ(recorded_failures, 4);
    expect_recorded("rhs <= lhs", "'3' vs. '2'");

    HPX_ASSERT_GT(lhs, rhs);
    HPX_TEST_EQ(recorded_failures, 5);
    expect_recorded("lhs > rhs", "'2' vs. '3'");

    HPX_ASSERT_GTE(lhs, rhs);
    HPX_TEST_EQ(recorded_failures, 6);
    expect_recorded("lhs >= rhs", "'2' vs. '3'");

    std::string const left = "left";
    std::string const right = "right";
    HPX_ASSERT_EQ(left, right);
    HPX_TEST_EQ(recorded_failures, 7);
    expect_recorded("left == right", "'left' vs. 'right'");

    // Both operands are evaluated only once, also when the assertion fails.
    int evaluations = 0;
    auto lhs_value = [&evaluations] {
        ++evaluations;
        return 4;
    };
    auto rhs_value = [&evaluations] {
        ++evaluations;
        return 5;
    };
    HPX_ASSERT_EQ(lhs_value(), rhs_value());
    HPX_TEST_EQ(evaluations, 2);
    HPX_TEST_EQ(recorded_failures, 8);

    // nullptr and null C-string operands are printed explicitly.
    char const* const null_string = nullptr;
    HPX_ASSERT_EQ(null_string, "right");
    HPX_TEST_EQ(recorded_failures, 9);
    expect_recorded("null_string == \"right\"", "'(null)' vs. 'right'");

    int* const null_ptr = nullptr;
    HPX_ASSERT_EQ(null_ptr, nullptr);
    HPX_TEST_EQ(recorded_failures, 9);
    HPX_ASSERT_NEQ(null_ptr, nullptr);
    HPX_TEST_EQ(recorded_failures, 10);
    HPX_TEST_EQ(recorded_expr, std::string("null_ptr != nullptr"));
    HPX_TEST(recorded_msg.find("'(null)'") != std::string::npos);

    int volatile volatile_value = 1;
    HPX_ASSERT_EQ(volatile_value, 2);
    HPX_TEST_EQ(recorded_failures, 11);
    expect_recorded("volatile_value == 2", "'1' vs. '2'");

    // The source location names the function containing the assertion, not
    // the comparison lambda.
    HPX_ASSERT_EQ(lhs, rhs);
    std::string const eq_function = recorded_function;
    HPX_ASSERT(false);
    HPX_TEST_EQ(recorded_function, eq_function);
#else
    int evaluations = 0;
    [[maybe_unused]] auto next = [&evaluations] { return ++evaluations; };

    HPX_ASSERT_EQ(next(), 0);
    HPX_ASSERT_NEQ(next(), 0);
    HPX_ASSERT_LT(next(), 0);
    HPX_ASSERT_LTE(next(), 0);
    HPX_ASSERT_GT(next(), 0);
    HPX_ASSERT_GTE(next(), 0);

    HPX_TEST_EQ(evaluations, 0);
    HPX_TEST_EQ(recorded_failures, 0);
#endif

    return hpx::util::report_errors();
}
