// Copyright Sascha Ochsenknecht 2009.
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt
// or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/program_options.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace hpx::program_options;
using namespace std;

// Test free function collect_unrecognized()
//
//  it collects the tokens of all not registered options. It can be used
//  to pass them to an own parser implementation

void test_unrecognize_cmdline()
{
    options_description desc;

    string content = "prg --input input.txt --optimization 4 --opt option";
    vector<string> tokens = split_unix(content);

    hpx::program_options::detail::cmdline cmd(tokens);
    cmd.set_options_description(desc);
    cmd.allow_unregistered();

    vector<option> opts = cmd.run();
    vector<string> result = collect_unrecognized(
        opts, collect_unrecognized_mode::include_positional);

    HPX_TEST_EQ(result.size(), std::size_t(7));
    HPX_TEST_EQ(result[0], "prg");
    HPX_TEST_EQ(result[1], "--input");
    HPX_TEST_EQ(result[2], "input.txt");
    HPX_TEST_EQ(result[3], "--optimization");
    HPX_TEST_EQ(result[4], "4");
    HPX_TEST_EQ(result[5], "--opt");
    HPX_TEST_EQ(result[6], "option");
}

void test_unrecognize_config()
{
    options_description desc;

    string content = " input = input.txt\n"
                     " optimization = 4\n"
                     " opt = option\n";

    stringstream ss(content);
    vector<option> opts = parse_config_file(ss, desc, true).options;
    vector<string> result = collect_unrecognized(
        opts, collect_unrecognized_mode::include_positional);

    HPX_TEST_EQ(result.size(), std::size_t(6));
    HPX_TEST_EQ(result[0], "input");
    HPX_TEST_EQ(result[1], "input.txt");
    HPX_TEST_EQ(result[2], "optimization");
    HPX_TEST_EQ(result[3], "4");
    HPX_TEST_EQ(result[4], "opt");
    HPX_TEST_EQ(result[5], "option");
}

void test_config_empty_section()
{
    options_description desc;

    string content = "[]\n"
                     " input = input.txt\n"
                     "[section]\n"
                     " optimization = 4\n"
                     "[]\n"
                     " opt = option\n";

    stringstream ss(content);
    vector<option> opts = parse_config_file(ss, desc, true).options;

    HPX_TEST_EQ(opts.size(), std::size_t(3));
    HPX_TEST_EQ(opts[0].string_key, "input");
    HPX_TEST_EQ(opts[0].value.size(), std::size_t(1));
    HPX_TEST_EQ(opts[0].value[0], "input.txt");
    HPX_TEST_EQ(opts[1].string_key, "section.optimization");
    HPX_TEST_EQ(opts[1].value.size(), std::size_t(1));
    HPX_TEST_EQ(opts[1].value[0], "4");
    HPX_TEST_EQ(opts[2].string_key, "opt");
    HPX_TEST_EQ(opts[2].value.size(), std::size_t(1));
    HPX_TEST_EQ(opts[2].value[0], "option");
}

int main(int /*ac*/, char** /*av*/)
{
    test_unrecognize_cmdline();
    test_unrecognize_config();
    test_config_empty_section();

    return hpx::util::report_errors();
}
