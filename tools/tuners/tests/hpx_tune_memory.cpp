//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A smoke test of hpx_tune's memory area: run the tool as a process of its
// own, with one run and few samples, and check what it wrote. The file has
// to hold a copy rate and an in-place rate for data in memory (and
// copy_bytes_per_ns with them), each between 1 and 4096 bytes per ns, and no
// rate for a level other than the shared last level, which
// task_size_chunk_size doesn't use; the report has to hold the area's part
// with a level for memory and its in-place rates; hpx_tune --check has to
// hold for the file, hold for one with rates of a private level only and
// report it as not used, hold for one with an in-place rate of memory only,
// and fail for one whose copy or in-place rate the runtime doesn't take
// (above 4096). The test checks the form of the files and that HPX
// takes their values, not whether the rates are good for the machine.
//
// HPX_TUNE_EXECUTABLE and HPX_TUNE_TEST_DIRECTORY are set by CMake.

#include <hpx/modules/format.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace {

    std::string const memory_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_memory.ini";
    std::string const report_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_memory.json";
    std::string const check_report_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_memory_check.json";
    std::string const wrong_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_memory_wrong.ini";
    std::string const private_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_memory_private.ini";
    std::string const private_report_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_memory_private.json";
    std::string const in_place_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_memory_in_place.ini";
    std::string const in_place_report_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_memory_in_place.json";
    std::string const wrong_in_place_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) +
        "/hpx_tune_memory_wrong_in_place.ini";

    // the shared last level as the runtime finds it (0 if none): the last
    // level up to L3 above the first processing unit, if more than one core
    // shares it
    int shared_level()
    {
        auto const& topo = hpx::threads::create_topology();
        for (int level = 3; level >= 1; --level)
        {
            hpx::threads::cache_info const info = topo.get_cache_info(0, level);
            if (info.size != 0 && info.cores != 0)
                return info.cores > 1 ? level : 0;
        }
        return 0;
    }

    // the text in double quotes, an argument of a command line (not
    // quoted, which std::quoted would take by argument-dependent lookup)
    std::string quote_text(std::string const& text)
    {
        return '"' + text + '"';
    }

    // run hpx_tune with the given arguments, return its exit code
    int run_tool(std::string const& arguments)
    {
        std::string command = hpx::util::format(
            "{} {}", quote_text(HPX_TUNE_EXECUTABLE), arguments);
#if defined(_WIN32)
        // cmd.exe drops the first and the last quote of a command that
        // starts with one
        command = quote_text(command);
#endif
        hpx::util::format_to(std::cout, "running: {}\n", command) << std::flush;
        return std::system(command.c_str());
    }

    std::string read_file(std::string const& name)
    {
        std::ifstream in(name);
        return std::string(std::istreambuf_iterator<char>(in),
            std::istreambuf_iterator<char>());
    }

    void check_rate(hpx::util::section const& file, std::string const& key)
    {
        std::string const value = file.get_entry(key, "");
        HPX_TEST_MSG(!value.empty(), key.c_str());
        if (!value.empty())
        {
            unsigned long const rate = std::stoul(value);
            HPX_TEST_MSG(rate >= 1 && rate <= 4096, key.c_str());
        }
    }
}    // namespace

int main()
{
    HPX_TEST_EQ(run_tool(hpx::util::format(
                    "--memory --memory-runs 1 --repeats 3 --output {} "
                    "--report {}",
                    quote_text(memory_file), quote_text(report_file))),
        0);

    {
        hpx::util::section file;
        file.read(memory_file);
        check_rate(file, "hpx.task_size_chunk_size.copy_bytes_per_ns_memory");
        check_rate(
            file, "hpx.task_size_chunk_size.in_place_bytes_per_ns_memory");
        check_rate(file, "hpx.task_size_chunk_size.copy_bytes_per_ns");

        // only the shared level's rates
        int const shared = shared_level();
        for (int level = 1; level <= 3; ++level)
        {
            for (char const* kind : {"copy", "in_place"})
            {
                std::string const key = hpx::util::format(
                    "hpx.task_size_chunk_size.{}_bytes_per_ns_l{}", kind,
                    level);
                if (level == shared)
                    check_rate(file, key);
                else
                    HPX_TEST_MSG(!file.has_entry(key), key.c_str());
            }
        }
    }
    {
        std::string const json = read_file(report_file);
        for (char const* member : {R"("areas": {"memory": {)", R"("runs": 1)",
                 R"("level": "memory")", R"("medians_between_runs": )",
                 R"("shared_level": )", R"("used_by_hpx": true)",
                 R"("in_place_runs": [{)", R"("in_place_bytes_per_ns": )",
                 R"("run_orders": ["copy_first"])"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
    }

    // the file checked: a child started with it reads back its rates
    HPX_TEST_EQ(run_tool(hpx::util::format("--memory --check {} --report {}",
                    quote_text(memory_file), quote_text(check_report_file))),
        0);
    {
        std::string const json = read_file(check_report_file);
        for (char const* member :
            {R"("check": {"memory": {"checked": true)", R"("failures": [])",
                R"("holds": true)", R"("probes": [)", R"("unused_levels": [])"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
    }

    // a rate of the L1 only, which no machine shares: accepted and not
    // used, so the runtime keeps copy_bytes_per_ns for every footprint and
    // the check holds, reporting the entry as not used
    if (shared_level() != 1)
    {
        {
            std::ofstream out(private_file);
            out << "[hpx.task_size_chunk_size]\n"
                   "copy_bytes_per_ns_l1 = 100\n"
                   "in_place_bytes_per_ns_l1 = 200\n";
        }
        HPX_TEST_EQ(
            run_tool(hpx::util::format("--memory --check {} --report {}",
                quote_text(private_file), quote_text(private_report_file))),
            0);
        std::string const json = read_file(private_report_file);
        for (char const* member :
            {R"("failures": [])", R"("unused_levels": ["l1"])"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
    }

    // an in-place rate of memory only: the runtime takes it for loops that
    // change data in place and copy_bytes_per_ns for every copy, the check
    // holds
    {
        {
            std::ofstream out(in_place_file);
            out << "[hpx.task_size_chunk_size]\n"
                   "in_place_bytes_per_ns_memory = 24\n";
        }
        HPX_TEST_EQ(
            run_tool(hpx::util::format("--memory --check {} --report {}",
                quote_text(in_place_file), quote_text(in_place_report_file))),
            0);
        std::string const json = read_file(in_place_report_file);
        for (char const* member :
            {R"("failures": [])", R"("runtime_in_place_bytes_per_ns": 24)",
                R"("runtime_bytes_per_ns": 16)"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
    }

    // an in-place rate the runtime doesn't take: it keeps the copy rate,
    // the check fails
    {
        std::ofstream out(wrong_in_place_file);
        out << "[hpx.task_size_chunk_size]\n"
               "in_place_bytes_per_ns_memory = 5000\n";
    }
    HPX_TEST_NEQ(
        run_tool("--memory --check " + quote_text(wrong_in_place_file)), 0);

    // a rate the runtime doesn't take (above 4096): it keeps the default,
    // the check fails
    {
        std::ofstream out(wrong_file);
        out << "[hpx.task_size_chunk_size]\n"
               "copy_bytes_per_ns_memory = 5000\n";
    }
    HPX_TEST_NEQ(run_tool("--memory --check " + quote_text(wrong_file)), 0);

    return hpx::util::report_errors();
}
