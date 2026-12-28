//  Copyright (c) 2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

int hpx_main(hpx::program_options::variables_map& vm)
{
    HPX_TEST_EQ(vm.count("integer_option"), static_cast<std::size_t>(1));
    HPX_TEST_EQ(vm["integer_option"].as<int>(), 42);

    HPX_TEST_EQ(vm.count("string_option"), static_cast<std::size_t>(1));
    HPX_TEST_EQ(vm["string_option"].as<std::string>(), std::string("42"));

    HPX_TEST_EQ(vm.count("float_option"), static_cast<std::size_t>(1));
    HPX_TEST_EQ(vm["float_option"].as<double>(), 42.0);

    // numbers keep all their digits
    HPX_TEST_EQ(
        vm["large_option"].as<std::int64_t>(), std::int64_t(1099511627776));
    HPX_TEST_EQ(vm["largest_option"].as<std::uint64_t>(),
        (std::numeric_limits<std::uint64_t>::max)());
    HPX_TEST_EQ(
        vm["negative_option"].as<std::int64_t>(), std::int64_t(-1099511627776));
    HPX_TEST_EQ(vm["precise_option"].as<double>(), 0.123456789012);

    // an integral number is an integer, however it is spelled
    HPX_TEST_EQ(vm["integral_option"].as<int>(), 42);

    // switches are given or not
    HPX_TEST_EQ(vm.count("bool_option"), static_cast<std::size_t>(1));
    HPX_TEST_EQ(vm.count("bool_option_off"), static_cast<std::size_t>(0));

    // options with a bool as their value get it, instead of their default
    HPX_TEST_EQ(vm["bool_value_on"].as<bool>(), true);
    HPX_TEST_EQ(vm["bool_value_off"].as<bool>(), false);
    HPX_TEST_EQ(vm["bool_implicit_on"].as<bool>(), true);
    HPX_TEST_EQ(vm["bool_implicit_off"].as<bool>(), false);

    // the same if the name is abbreviated
    HPX_TEST_EQ(vm["bool_abbreviated_option"].as<bool>(), false);

    // a switch that is off isn't given, even if its name is ambiguous
    HPX_TEST_EQ(
        vm.count("feature:verbose:enabled"), static_cast<std::size_t>(0));

    HPX_TEST_EQ(vm.count("array_option"), static_cast<std::size_t>(1));
    HPX_TEST((vm["array_option"].as<std::vector<int>>() ==
        std::vector<int>{1, 2, 3, 4, 5}));

    HPX_TEST_EQ(vm.count("base:option"), static_cast<std::size_t>(1));
    HPX_TEST_EQ(vm["base:option"].as<int>(), 42);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("integer_option", value<int>(), "test integer_option")
        ("string_option", value<std::string>(), "test string_option")
        ("float_option", value<double>(), "test float_option")
        ("large_option", value<std::int64_t>(), "test large_option")
        ("largest_option", value<std::uint64_t>(), "test largest_option")
        ("negative_option", value<std::int64_t>(), "test negative_option")
        ("precise_option", value<double>(), "test precise_option")
        ("integral_option", value<int>(), "test integral_option")
        ("bool_option", "test bool_option")
        ("bool_option_off", "test bool_option_off")
        ("bool_value_on", value<bool>()->default_value(false),
            "test bool_value_on")
        ("bool_value_off", value<bool>()->default_value(true),
            "test bool_value_off")
        ("bool_implicit_on",
            value<bool>()->default_value(false)->implicit_value(true),
            "test bool_implicit_on")
        ("bool_implicit_off",
            value<bool>()->default_value(true)->implicit_value(true),
            "test bool_implicit_off")
        ("bool_abbreviated_option", value<bool>()->default_value(true),
            "test bool_abbreviated_option")
        ("feature*", "test feature")
        ("feature:verbose*", "test feature:verbose")
        ("array_option", value<std::vector<int>>()->composing(),
            "test array_option")
        ("base:option", value<int>(), "test base:option")
    ;
    // clang-format on

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
