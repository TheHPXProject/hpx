//  Copyright (c) 2026 The HPX Project
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The lines printed by --hpx:print-counter-format=jsonl: one JSON object for
// each counter and evaluation, and nothing else.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace {

    // needs more digits than a stream prints by default
    std::int64_t scalar_value(bool)
    {
        return 1234567;
    }

    std::vector<std::int64_t> array_values(bool)
    {
        return {1, 2, 3};
    }

    void register_counter_types()
    {
        namespace pc = hpx::performance_counters;

        // the unit has characters that JSON needs escaped
        pc::install_counter_type("/jsonl/scalar", &scalar_value,
            "returns a constant", R"(a"b\c)", pc::counter_type::raw);
        pc::install_counter_type(
            "/jsonl/array", &array_values, "returns constant values");
    }

    std::vector<std::string> print_counters(
        std::vector<std::string> const& names, char const* description)
    {
        std::string const file = "print_counters_jsonl_test.jsonl";

        hpx::util::query_counters qc(names, std::vector<std::string>{},
            /* interval = */ 3600000, file, "jsonl", std::vector<std::string>{},
            /* csv_header = */ true, /* print_counters_locally = */ false,
            /* counter_types = */ false);
        qc.start();

        // start() evaluates the counters once, look at the next evaluation only
        hpx::filesystem::remove(file);
        HPX_TEST(qc.evaluate_counters(false, description, true));
        qc.stop_evaluating_counters(true);

        std::vector<std::string> lines;
        {
            std::ifstream in(file);
            for (std::string line; std::getline(in, line); /**/)
                lines.push_back(line);
        }
        hpx::filesystem::remove(file);
        return lines;
    }

    // The evaluation count and the time depend on what ran before: check that
    // the member is a number, and replace it.
    std::string without_number(std::string line, std::string const& name)
    {
        std::string const key = "\"" + name + "\": ";
        std::size_t const pos = line.find(key);
        HPX_TEST(pos != std::string::npos);
        if (pos == std::string::npos)
            return line;

        std::size_t const begin = pos + key.size();
        std::size_t const end = line.find(',', begin);
        HPX_TEST(end != std::string::npos && end != begin);
        HPX_TEST_EQ(line.find_first_not_of("0123456789.e+-", begin), end);
        return line.replace(begin, end - begin, "N");
    }

    std::string normalize(std::string const& line)
    {
        return without_number(without_number(line, "count"), "time_s");
    }

    std::string const scalar_line =
        R"("name": "/jsonl{locality#0/total}/scalar", "type": "raw", )"
        R"("unit": "a\"b\\c", "count": N, "time_s": N, "value": 1234567})";
    std::string const array_line =
        R"("name": "/jsonl{locality#0/total}/array", "type": "raw_values", )"
        R"("unit": "", "count": N, "time_s": N, "values": [1, 2, 3]})";

    void test_scalar_and_array()
    {
        std::vector<std::string> const lines =
            print_counters({"/jsonl{locality#0/total}/scalar",
                               "/jsonl{locality#0/total}/array"},
                nullptr);

        HPX_TEST_EQ(lines.size(), std::size_t(2));
        if (lines.size() == 2)
        {
            HPX_TEST_EQ(normalize(lines[0]), R"({"schema": 1, )" + scalar_line);
            HPX_TEST_EQ(normalize(lines[1]), R"({"schema": 1, )" + array_line);
        }
    }

    // The other formats print the description on a line of its own, which
    // isn't JSON (HPX does so for --hpx:print-counter-at=startup).
    void test_description()
    {
        std::vector<std::string> const lines =
            print_counters({"/jsonl{locality#0/total}/scalar"}, "startup");

        HPX_TEST_EQ(lines.size(), std::size_t(1));
        if (lines.size() == 1)
        {
            HPX_TEST_EQ(normalize(lines[0]),
                R"({"schema": 1, "description": "startup", )" + scalar_line);
        }
    }
}    // namespace

int hpx_main()
{
    test_scalar_and_array();
    test_description();

    return hpx::finalize();
}

int main(int argc, char** argv)
{
    hpx::register_startup_function(&register_counter_types);
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
