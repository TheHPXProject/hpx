//  Copyright (c) 2026 Vaatsalya Srivastava
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verifies the result of the /arithmetics counters: the operation is applied
// to the values of the base counters in the order they are given.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdint>
#include <string>

// installs a counter type that always returns 'value' and returns the full
// name of its counter
std::string install_fixed_counter(std::string const& object, std::int64_t value)
{
    hpx::performance_counters::install_counter_type(
        "/" + object + "/value", [value](bool) { return value; },
        "returns a fixed value");

    return "/" + object + "{locality#0/total}/value";
}

std::int64_t evaluate(std::string const& name)
{
    hpx::performance_counters::performance_counter counter(name);
    return counter.get_value<std::int64_t>(hpx::launch::sync);
}

void test_arithmetics(
    std::string const& op, std::string const& parameters, std::int64_t expected)
{
    std::string const name = "/arithmetics/" + op + "@" + parameters;
    HPX_TEST_EQ_MSG(evaluate(name), expected, name);
}

int main()
{
    std::string const a = install_fixed_counter("testa", 12);
    std::string const b = install_fixed_counter("testb", 3);
    std::string const c = install_fixed_counter("testc", 2);

    test_arithmetics("add", a + "," + b + "," + c, 17);
    test_arithmetics("multiply", a + "," + b + "," + c, 72);

    test_arithmetics("subtract", a + "," + b + "," + c, 7);
    test_arithmetics("subtract", a + "," + b, 9);
    test_arithmetics("subtract", a, 12);

    test_arithmetics("divide", a + "," + b + "," + c, 2);
    test_arithmetics("divide", a + "," + b, 4);

    return hpx::util::report_errors();
}
#endif
