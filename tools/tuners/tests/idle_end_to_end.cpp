//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The idle area end to end: hpx_tune --check
// starts children with a file and compares each pool's idle settings with
// the row the runtime's lookup should take. Files the tool wrote and files
// written by hand have to hold; a child given another value than the file
// says (--check-ini) has to fail, so that the check is known to be able to
// fail. The check compares with the file, not with the machine, so the test
// holds on any machine. Each step prints its result, and the end lists the
// steps that failed.
//
// HPX_TUNE_EXECUTABLE and HPX_TUNE_TEST_DIRECTORY are set by CMake.

#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {

    std::string const directory = HPX_TUNE_TEST_DIRECTORY;

    // run hpx_tune with the given arguments, return its exit code
    int run_tool(std::string const& arguments)
    {
        std::string command =
            "\"" + std::string(HPX_TUNE_EXECUTABLE) + "\" " + arguments;
#if defined(_WIN32)
        // cmd.exe drops the first and the last quote of a command that
        // starts with one
        command = "\"" + command + "\"";
#endif
        std::cout << "running: " << command << std::endl;
        return std::system(command.c_str());
    }

    std::string in_quotes(std::string const& text)
    {
        return "\"" + text + "\"";
    }

    std::string read_file(std::string const& name)
    {
        std::ifstream in(name);
        return std::string(std::istreambuf_iterator<char>(in),
            std::istreambuf_iterator<char>());
    }

    void write_file(std::string const& name, std::string const& text)
    {
        std::ofstream out(name);
        out << text;
    }

    int run_check(std::string const& file, std::string const& more = "")
    {
        return run_tool("--idle --check " + in_quotes(file) + more);
    }

    // the result of each step, printed when it is known and again at the
    // end, so that the output of the one test shows which steps failed
    class step_results
    {
    public:
        void add(std::string const& name, bool const passed)
        {
            std::cout << (passed ? "step passed: " : "step FAILED: ") << name
                      << std::endl;
            HPX_TEST_MSG(passed, name);
            results_.emplace_back(name, passed);
        }

        void summarize() const
        {
            auto const passed = std::count_if(results_.begin(), results_.end(),
                [](auto const& result) { return result.second; });
            std::cout << passed << " of " << results_.size() << " steps passed"
                      << std::endl;
            for (auto const& [name, ok] : results_)
            {
                if (!ok)
                    std::cout << "  FAILED: " << name << std::endl;
            }
        }

    private:
        std::vector<std::pair<std::string, bool>> results_;
    };
}    // namespace

int main()
{
    step_results steps;

    // 1: the tool's own file, two configurations, rows for pools of any size
    std::string const any_size = directory + "/idle_e2e_any_size.ini";
    steps.add("1: the tool's own file, written",
        run_tool("--idle --repeats 3 --idle-runs 2 --configuration "
                 "local-priority-fifo --configuration "
                 "local-priority-tuned-fifo:static --output " +
            in_quotes(any_size)) == 0);
    steps.add("1: the tool's own file, checked", run_check(any_size) == 0);

    // 2: the tool's file with rows of one pool size only: the pool of that
    // size gets its row, with the cap measured for it, the other the plain
    // settings; the cap written without checking for a slower state
    // (--idle-uncapped-runs 0), so that the row has one on any machine
    std::string const by_size = directory + "/idle_e2e_by_size.ini";
    steps.add("2: rows of one pool size, written",
        run_tool("--idle --repeats 3 --idle-runs 2 --idle-uncapped-runs 0 "
                 "--pool-size 1 --output " +
            in_quotes(by_size)) == 0);
    steps.add("2: rows of one pool size, with a cap",
        read_file(by_size).find("fast_idle_cap_time") != std::string::npos);
    steps.add("2: rows of one pool size, checked", run_check(by_size) == 0);

    // 3: written by hand, setting by setting: the longest step only in the
    // row for any size, the spin and the cap only in the row of one worker
    std::string const partial = directory + "/idle_e2e_partial.ini";
    write_file(partial,
        "[hpx.idle_tuning.local-priority-fifo.none]\n"
        "max_idle_backoff_time = 3000\n"
        "\n"
        "[hpx.idle_tuning.local-priority-fifo.none.1]\n"
        "min_idle_backoff_time = 70\n"
        "fast_idle_cap_time = 900\n");
    steps.add("3: setting by setting, checked", run_check(partial) == 0);

    // 4: written by hand, invalid values: ignored by the runtime and by the
    // check alike
    std::string const invalid = directory + "/idle_e2e_invalid.ini";
    write_file(invalid,
        "[hpx.idle_tuning.local-priority-fifo.none]\n"
        "max_idle_backoff_time = -5\n"
        "min_idle_backoff_time = many\n");
    steps.add("4: invalid values, checked", run_check(invalid) == 0);

    // 5: the children run with another longest step than the file's row
    // says: the check has to fail, on that value (not because a child
    // couldn't start)
    std::string const report = directory + "/idle_e2e_must_fail.json";
    steps.add("5: another value than the file says, the check fails",
        run_check(any_size,
            " --check-ini=hpx.idle_tuning.local-priority-fifo.none."
            "max_idle_backoff_time=12345 --report " +
                in_quotes(report)) != 0);
    steps.add("5: the failure names the value",
        read_file(report).find("max_idle_backoff_time 12345, the row "
                               "for any size says") != std::string::npos);

    // 6: the same for the cap of the fast idle rounds, a setting of the pool
    std::string const cap_report = directory + "/idle_e2e_cap_must_fail.json";
    steps.add("6: another cap than the file says, the check fails",
        run_check(by_size,
            " --check-ini=hpx.idle_tuning.local-priority-fifo.none.1."
            "fast_idle_cap_time=4321 --report " +
                in_quotes(cap_report)) != 0);
    steps.add("6: the failure names the cap",
        read_file(cap_report)
                .find("fast_idle_cap_time 4321, the row of 1 "
                      "workers says") != std::string::npos);

    steps.summarize();
    return hpx::util::report_errors();
}
