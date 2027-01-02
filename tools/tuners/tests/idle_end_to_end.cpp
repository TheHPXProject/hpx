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

#include <hpx/config.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

    std::string const directory = HPX_TUNE_TEST_DIRECTORY;

    std::string in_quotes(std::string const& text)
    {
        return '"' + text + '"';
    }

    // run hpx_tune with the given arguments, return its exit code
    int run_tool(std::string const& arguments)
    {
        std::string command = hpx::util::format(
            "{} {}", in_quotes(HPX_TUNE_EXECUTABLE), arguments);
#if defined(_WIN32)
        // cmd.exe drops the first and the last quote of a command that
        // starts with one
        command = in_quotes(command);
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

    // the number of the member name in the first object member section of
    // the JSON text hpx_tune writes, NaN if there is none
    double json_number(std::string const& text, std::string const& section,
        std::string const& name)
    {
        std::size_t pos = text.find(hpx::util::format(R"("{}": )", section));
        if (pos != std::string::npos)
        {
            std::string const member = hpx::util::format(R"("{}": )", name);
            pos = text.find(member, pos);
            if (pos != std::string::npos)
            {
                return std::strtod(text.c_str() + pos + member.size(), nullptr);
            }
        }
        return std::numeric_limits<double>::quiet_NaN();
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
            hpx::util::format_to(
                std::cout, "step {}: {}\n", passed ? "passed" : "FAILED", name)
                << std::flush;
            HPX_TEST_MSG(passed, name);
            results_.emplace_back(name, passed);
        }

        void summarize() const
        {
            auto const passed = std::count_if(results_.begin(), results_.end(),
                [](auto const& result) { return result.second; });
            hpx::util::format_to(
                std::cout, "{} of {} steps passed\n", passed, results_.size());
            for (auto const& [name, ok] : results_)
            {
                if (!ok)
                    hpx::util::format_to(std::cout, "  FAILED: {}\n", name);
            }
            std::cout << std::flush;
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

    // 2: the tool's file with the cap of one pool size: the row for any size
    // gets the settings, the row of that size only the cap measured for it;
    // the cap written without checking for a slower state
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

    // 7: the tuned scheduler with the adaptive tuner among its parts: the
    // tool writes the row of that scheduler and tuner (adaptive-spin, as the
    // runtime reads it for any list with that part) with the tuner's
    // settings (the wake cost), and the check finds the tuner started from
    // them
    std::string const adaptive = directory + "/idle_e2e_adaptive.ini";
    std::string const adaptive_report = directory + "/idle_e2e_adaptive.json";
    steps.add("7: adaptive-spin, written",
        run_tool(hpx::util::format(
            "--idle --repeats 3 --idle-runs 2 --configuration "
            "local-priority-tuned-fifo:adaptive-spin,null --output {} "
            "--report {}",
            in_quotes(adaptive), in_quotes(adaptive_report))) == 0);
    std::string const adaptive_text = read_file(adaptive);
    steps.add("7: adaptive-spin, the row of the scheduler and tuner",
        adaptive_text.find(
            "[hpx.idle_tuning.local-priority-tuned-fifo.adaptive-spin]") !=
            std::string::npos);
    // the wake cost is written where waking a sleeping thread took longer
    // than waking a spinning one (not so on every host, such as a CI runner
    // with a timer of 15.6 ms); the report has both times
    std::string const adaptive_report_text = read_file(adaptive_report);
    double const asleep =
        json_number(adaptive_report_text, "asleep_us", "median");
    double const spinning =
        json_number(adaptive_report_text, "spinning_us", "median");
    steps.add("7: adaptive-spin, the wake up times in the report",
        !std::isnan(asleep) && !std::isnan(spinning));
    steps.add("7: adaptive-spin, the wake cost in it where measured",
        (adaptive_text.find(".adaptive-spin.wake_cost = ") !=
            std::string::npos) == (asleep > spinning));
    // the spin weight is written where the slowdown spinning neighbours
    // cause was measured (not on a host of one core, nor where the tool
    // can't bind the threads to their cores); the report has the slowdowns,
    // -1 where they weren't measured
    double const neighbour =
        json_number(adaptive_report_text, "spin_cost", "neighbour");
    double const all_others =
        json_number(adaptive_report_text, "spin_cost", "all_others");
    steps.add("7: adaptive-spin, the spin cost in the report",
        !std::isnan(neighbour) && !std::isnan(all_others));
    bool const spin_measured = (std::max) (neighbour, all_others) >= 0.0;
    steps.add("7: adaptive-spin, the spin weight in it where measured",
        (adaptive_text.find(".adaptive-spin.spin_weight = ") !=
            std::string::npos) == spin_measured);
    steps.add("7: adaptive-spin, checked", run_check(adaptive) == 0);

    // 8: written by hand, the tuner's settings for any size and for one
    // worker: the starting scale of the rounds and the wake cost, setting
    // by setting
    std::string const tuner_rows = directory + "/idle_e2e_tuner_rows.ini";
    write_file(tuner_rows,
        "[hpx.idle_tuning.local-priority-tuned-fifo.adaptive-spin]\n"
        "idle_backoff_rounds_scale = 2\n"
        "\n"
        "[hpx.idle_tuning.local-priority-tuned-fifo.adaptive-spin.adaptive-"
        "spin]\n"
        "wake_cost = 42.5\n"
        "\n"
        "[hpx.idle_tuning.local-priority-tuned-fifo.adaptive-spin.1.adaptive-"
        "spin]\n"
        "wake_cost = 17.25\n");
    steps.add(
        "8: the tuner's settings by hand, checked", run_check(tuner_rows) == 0);

    // 9: the children's tuner given another wake cost than the row says (the
    // row wins over hpx.scheduler_tuner.adaptive-spin.wake_cost, so the child's
    // entry has to be the row's): the check has to fail, on that value. The row
    // of one worker is the one every host's check reads (its first pool has one
    // worker; a second pool, for the row for any size, needs three cores or
    // more)
    std::string const tuner_report =
        directory + "/idle_e2e_tuner_must_fail.json";
    steps.add("9: another wake cost than the file says, the check fails",
        run_check(tuner_rows,
            " --check-ini=hpx.idle_tuning.local-priority-tuned-fifo."
            "adaptive-spin.1.adaptive-spin.wake_cost=99 --report " +
                in_quotes(tuner_report)) != 0);
    steps.add("9: the failure names the wake cost",
        read_file(tuner_report)
                .find("wake_cost 99, the row of 1 workers "
                      "says 17.25") != std::string::npos);

    // 10: the tuned scheduler without a tuner gets the runtime's default
    // tuner (static), the row its pools read, never "none"
    std::string const default_tuner = directory + "/idle_e2e_default_tuner.ini";
    steps.add("10: the tuned scheduler without a tuner, written",
        run_tool("--idle --repeats 3 --idle-runs 0 --configuration "
                 "local-priority-tuned-fifo --output " +
            in_quotes(default_tuner)) == 0);
    std::string const default_text = read_file(default_tuner);
    // the runtime's default tuner: ${HPX_SCHEDULER_TUNER:static}, the
    // environment being the children's too; its row is the one the runtime
    // reads for it (adaptive-spin for a list with it, else static)
    char const* const env_tuner = std::getenv("HPX_SCHEDULER_TUNER");
    std::string const expected_tuner =
        hpx::threads::policies::idle_tuning_tuner(
            env_tuner != nullptr && *env_tuner != '\0' ? env_tuner : "static");
    steps.add("10: the row of the runtime's default tuner",
        default_text.find(
            hpx::util::format("[hpx.idle_tuning.local-priority-tuned-fifo.{}]",
                expected_tuner)) != std::string::npos &&
            default_text.find("local-priority-tuned-fifo.none") ==
                std::string::npos);

    // 11: a tuner for a scheduler that has none: an error, no file
    std::string const no_tuner = directory + "/idle_e2e_no_tuner.ini";
    steps.add("11: a tuner for another scheduler, refused",
        run_tool("--idle --repeats 3 --idle-runs 0 --configuration "
                 "local-priority-fifo:static --output " +
            in_quotes(no_tuner)) != 0);

    std::string const none_tuner = directory + "/idle_e2e_none_tuner.ini";
    steps.add("12: none as the tuned scheduler's tuner, refused",
        run_tool("--idle --repeats 3 --idle-runs 0 --configuration "
                 "local-priority-tuned-fifo:none --output " +
            in_quotes(none_tuner)) != 0);

    std::string const legacy_none = directory + "/idle_e2e_legacy_none.ini";
    write_file(legacy_none,
        "[hpx.idle_tuning.local-priority-tuned-fifo.none]\n"
        "max_idle_backoff_time = 3000\n");
    steps.add("13: a legacy none row for the tuned scheduler, not checked",
        run_check(legacy_none) == 0);

#if defined(HPX_HAVE_WORK_REQUESTING_SCHEDULERS)
    // 14: the tuned work-requesting scheduler without a tuner gets the
    // runtime's default tuner as well, never "none", and its rows are checked
    // with its pools
    std::string const wr_default =
        directory + "/idle_e2e_workrequesting_default_tuner.ini";
    steps.add("14: the tuned work-requesting scheduler without a tuner, "
              "written",
        run_tool("--idle --repeats 3 --idle-runs 0 --configuration "
                 "local-workrequesting-tuned-fifo --output " +
            in_quotes(wr_default)) == 0);
    std::string const wr_default_text = read_file(wr_default);
    steps.add("14: the row of the runtime's default tuner",
        wr_default_text.find(hpx::util::format(
            "[hpx.idle_tuning.local-workrequesting-tuned-fifo.{}]",
            expected_tuner)) != std::string::npos &&
            wr_default_text.find("local-workrequesting-tuned-fifo.none") ==
                std::string::npos);
    // --check also passes a row it skips, so the report has to show that the
    // row was compared with what the scheduler's pool read back
    std::string const wr_report =
        directory + "/idle_e2e_workrequesting_checked.json";
    steps.add("14: the tuned work-requesting scheduler's rows, checked",
        run_check(wr_default, " --report " + in_quotes(wr_report)) == 0);
    steps.add("14: the check compared the row with the scheduler's pool",
        read_file(wr_report).find(hpx::util::format(
            "local-workrequesting-tuned-fifo.{}, pool default of",
            expected_tuner)) != std::string::npos);

    // the children run with another longest step than the row says: the check
    // has to fail, on that value
    std::string const wr_fail_report =
        directory + "/idle_e2e_workrequesting_must_fail.json";
    steps.add("14: another value than the file says, the check fails",
        run_check(wr_default,
            hpx::util::format(" --check-ini=hpx.idle_tuning."
                              "local-workrequesting-tuned-fifo.{}."
                              "max_idle_backoff_time=12345 --report ",
                expected_tuner) +
                in_quotes(wr_fail_report)) != 0);
    steps.add("14: the failure names the value",
        read_file(wr_fail_report)
                .find("max_idle_backoff_time 12345, the row for any size "
                      "says") != std::string::npos);

    // 15: the tuned work-requesting scheduler with a tuner named
    std::string const wr_static =
        directory + "/idle_e2e_workrequesting_static.ini";
    steps.add("15: the tuned work-requesting scheduler with a tuner, written",
        run_tool("--idle --repeats 3 --idle-runs 0 --configuration "
                 "local-workrequesting-tuned-fifo:static --output " +
            in_quotes(wr_static)) == 0);
    steps.add("15: the row of that tuner",
        read_file(wr_static).find(
            "[hpx.idle_tuning.local-workrequesting-tuned-fifo.static]") !=
            std::string::npos);
#endif

    steps.summarize();
    return hpx::util::report_errors();
}
