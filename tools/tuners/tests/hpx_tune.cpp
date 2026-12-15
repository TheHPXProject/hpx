//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A smoke test of hpx_tune's idle area: run the tool as a process of its own,
// twice, and check the files it wrote: the first by starting the HPX runtime
// with it (--hpx:config) and reading the runtime's configuration, so that the
// file is known to be accepted, the second with HPX's ini reader alone (the
// runtime is started once per process). A file has to hold the host's
// fingerprint and one idle section per configuration, for pools of any size
// or per pool size asked for, with valid backoff times. The first run writes a
// report too (--report), which has to hold the fingerprint and the idle area's
// measurements. The test checks the form of the files, not whether the
// settings are good for the machine. The tool's --check of the first file and
// of a file without a fingerprint has to succeed, of a missing file and
// together with --output to fail.
//
// HPX_TUNE_EXECUTABLE and HPX_TUNE_TEST_DIRECTORY are set by CMake.

#include <hpx/init.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tuning.hpp>
#include <hpx/version.hpp>

#include "../child.hpp"

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

    using hpx_tune::in_quotes;

    // the two runs of the tool: its defaults, and an explicit configuration
    // and pool size
    std::string const default_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_default.ini";
    std::string const explicit_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_explicit.ini";
    // the report of the first run
    std::string const report_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_default.json";
    // the report of the check of the first file
    // a file written by hand, without a fingerprint
    std::string const hand_written_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_hand_written.ini";
    std::string const check_report_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_check.json";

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

    // where the entries are read from: the runtime's configuration, or a file
    // read with HPX's ini reader
    hpx::util::section const* file_entries = nullptr;

    std::string entry(std::string const& key)
    {
        return file_entries != nullptr ? file_entries->get_entry(key, "") :
                                         hpx::get_config_entry(key, "");
    }

    // the value of an idle setting of a section, -1 if it is missing or not a
    // number
    double backoff_time(std::string const& section, char const* key)
    {
        std::string const value =
            entry(hpx::util::format("{}.{}", section, key));
        if (value.empty())
            return -1.0;
        try
        {
            std::size_t pos = 0;
            double const result = std::stod(value, &pos);
            return pos == value.size() ? result : -1.0;
        }
        catch (...)
        {
            return -1.0;
        }
    }

    void check_idle_section(std::string const& section)
    {
        double const spin = backoff_time(section, "min_idle_backoff_time");
        double const longest = backoff_time(section, "max_idle_backoff_time");
        HPX_TEST_MSG(spin > 0.0,
            hpx::util::format("{}: min_idle_backoff_time", section));
        HPX_TEST_MSG(longest > 0.0,
            hpx::util::format("{}: max_idle_backoff_time", section));
        HPX_TEST_MSG(
            spin <= longest, hpx::util::format("{}: spin > longest", section));
    }

    void check_fingerprint()
    {
        hpx::tuning::machine_description const machine =
            hpx::tuning::describe_machine(hpx::threads::get_topology());

        // the fingerprint describes this machine and this build
        HPX_TEST_EQ(entry("hpx.tuning.fingerprint.cores"),
            std::to_string(machine.cores));
        HPX_TEST_EQ(
            entry("hpx.tuning.fingerprint.pus"), std::to_string(machine.pus));
        HPX_TEST_EQ(entry("hpx.tuning.fingerprint.hpx_version"),
            hpx::full_version_as_string());
    }

    // the defaults: one section of the default scheduler for pools of any
    // size, and none per size
    void check_default_file()
    {
        check_fingerprint();

        check_idle_section("hpx.idle_tuning.local-priority-fifo.none");

        hpx::tuning::machine_description const machine =
            hpx::tuning::describe_machine(hpx::threads::get_topology());
        for (std::size_t const size : machine.pool_sizes)
        {
            HPX_TEST_EQ(entry(hpx::util::format(
                            "hpx.idle_tuning.local-priority-fifo.none.{}."
                            "min_idle_backoff_time",
                            size)),
                std::string());
        }
    }

    // only the configuration asked for: its settings in the row for any
    // size, the row of the pool size asked for with only the cap measured
    // for it (one size: there is no other for it to agree with)
    void check_explicit_file()
    {
        check_fingerprint();

        check_idle_section("hpx.idle_tuning.local-priority-tuned-fifo.static");
        HPX_TEST_EQ(entry("hpx.idle_tuning.local-priority-fifo.none."
                          "min_idle_backoff_time"),
            std::string());
        HPX_TEST_EQ(entry("hpx.idle_tuning.local-priority-tuned-fifo.static.2."
                          "min_idle_backoff_time"),
            std::string());
        HPX_TEST_EQ(entry("hpx.idle_tuning.local-priority-tuned-fifo.static.2."
                          "max_idle_backoff_time"),
            std::string());

        hpx::tuning::machine_description const machine =
            hpx::tuning::describe_machine(hpx::threads::get_topology());
        if (machine.cores >= 2)
        {
            HPX_TEST_NEQ(
                entry("hpx.idle_tuning.local-priority-tuned-fifo.static.2."
                      "fast_idle_cap_time"),
                std::string());
        }
    }

    // the report of the first run: the version, the fingerprint and the
    // idle area's measurements and settings (its form, not a JSON parse)
    void check_report()
    {
        std::string const json = read_file(report_file);
        HPX_TEST_EQ(
            json.find(R"({"hpx_tune": )" +
                hpx::tuning::json_string(hpx::full_version_as_string()) +
                R"(, "written": )"),
            std::string::size_type(0));
        HPX_TEST(json.find(R"(, "fingerprint": {"host_name": {"value": )") !=
            std::string::npos);
        HPX_TEST(json.find(R"("pus": {"value": ")" +
                     std::to_string(hpx::tuning::describe_machine(
                         hpx::threads::get_topology())
                             .pus) +
                     R"(", "compared": true})") != std::string::npos);
        // one member, split for the line length (outside of the list, where
        // two adjacent literals would look like a missing comma)
        char const configurations[] =
            R"("configurations": [{"scheduler": )"
            R"("local-priority-fifo", "tuner": "none"}])";
        for (char const* member : {R"("areas": {"idle": {)", configurations,
                 R"("clock_read_ns": {"count": 3, )",
                 R"("spin_rate_rounds_per_us": {)", R"("timed_waits": [{)",
                 R"("wake_up": {"asleep_us": {)",
                 R"("settings": [{"key": "hpx.)"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
        HPX_TEST(json.size() > 5);
        HPX_TEST_EQ(json.substr(json.size() - 5), std::string("]}}}\n"));
    }

    int check_with_runtime()
    {
        check_default_file();
        return hpx::local::finalize();
    }
}    // namespace

// child.hpp's run_program: a program started without a shell gets its
// arguments as they are, and its prefixed lines come back
void test_run_program()
{
    // one argument with blanks, quotes and backslashes, echoed back
    std::string const text = R"(a b "q" c:\x\ \"d\\)";
    hpx_tune::child_output const echoed =
        hpx_tune::run_program({HPX_TUNE_CMAKE_COMMAND, "-E", "echo",
                                  hpx_tune::child_line_prefix("test") + text},
            "test");
    HPX_TEST_EQ(echoed.exit_code, 0);
    HPX_TEST_EQ(echoed.lines.size(), std::size_t(1));
    if (!echoed.lines.empty())
        HPX_TEST_EQ(echoed.lines.front(), text);

    // the exit code of a program that fails
    hpx_tune::child_output const refused = hpx_tune::run_program(
        {HPX_TUNE_EXECUTABLE, "--child=no_such_area"}, "test");
    HPX_TEST_NEQ(refused.exit_code, 0);
    HPX_TEST(refused.lines.empty());

    // a program that doesn't exist
    bool thrown = false;
    try
    {
        hpx_tune::run_program(
            {std::string(HPX_TUNE_TEST_DIRECTORY) + "/no_such_program"},
            "test");
    }
    catch (std::runtime_error const&)
    {
        thrown = true;
    }
    HPX_TEST(thrown);

#if defined(_WIN32)
    // a program named with its directory but without its extension is
    // started as CreateProcess does it, with .exe appended
    {
        std::string cmake = HPX_TUNE_CMAKE_COMMAND;
        if (cmake.size() > 4 && cmake.compare(cmake.size() - 4, 4, ".exe") == 0)
        {
            cmake.resize(cmake.size() - 4);
        }
        hpx_tune::child_output const out = hpx_tune::run_program(
            {cmake, "-E", "echo", hpx_tune::child_line_prefix("test") + "y"},
            "test");
        HPX_TEST_EQ(out.exit_code, 0);
        HPX_TEST_EQ(out.lines.size(), std::size_t(1));
        if (!out.lines.empty())
            HPX_TEST_EQ(out.lines.front(), std::string("y"));
    }

    // a bare program name is left to CreateProcess's own search, which looks
    // in the system directory before the PATH: a program of that name on the
    // PATH (here a copy of CMake named cmd.exe) isn't taken
    {
        std::filesystem::path const decoys =
            std::filesystem::path(HPX_TUNE_TEST_DIRECTORY) / "lookup_decoys";
        std::filesystem::create_directories(decoys);
        std::filesystem::copy_file(HPX_TUNE_CMAKE_COMMAND, decoys / "cmd.exe",
            std::filesystem::copy_options::overwrite_existing);

        char const* const old_path = std::getenv("PATH");
        std::string const saved = old_path != nullptr ? old_path : "";
        _putenv_s("PATH", decoys.string().c_str());
        hpx_tune::child_output found;
        bool started = true;
        try
        {
            found = hpx_tune::run_program(
                {"cmd", "/c", "echo",
                    hpx_tune::child_line_prefix("test") + "x"},
                "test");
        }
        catch (std::runtime_error const&)
        {
            started = false;
        }
        _putenv_s("PATH", saved.c_str());
        HPX_TEST(started);
        HPX_TEST_EQ(found.exit_code, 0);
        HPX_TEST_EQ(found.lines.size(), std::size_t(1));
        if (!found.lines.empty())
            HPX_TEST_EQ(found.lines.front(), std::string("x"));
    }
#else
    // a bare program name is looked for as execvp does: in the PATH's
    // entries in their order, an empty entry being the working directory,
    // and not at all in the working directory otherwise. Two scripts of the
    // same name, one in the working directory and one in a directory of
    // their own, tell which one ran.
    {
        std::string const name = "hpx_tune_lookup_probe";
        std::filesystem::path const in_cwd =
            std::filesystem::current_path() / name;
        std::filesystem::path const dir =
            std::filesystem::path(HPX_TUNE_TEST_DIRECTORY) / "lookup_probes";
        std::filesystem::create_directories(dir);
        auto const write_probe = [](std::filesystem::path const& file,
                                     std::string const& which) {
            {
                std::ofstream out(file);
                hpx::util::format_to(out, "#!/bin/sh\necho {}{}\n",
                    hpx_tune::child_line_prefix("test"), which);
            }
            std::filesystem::permissions(file,
                std::filesystem::perms::owner_all |
                    std::filesystem::perms::group_read |
                    std::filesystem::perms::group_exec |
                    std::filesystem::perms::others_read |
                    std::filesystem::perms::others_exec);
        };
        write_probe(in_cwd, "cwd");
        write_probe(dir / name, "dir");

        // the probe that ran with the given PATH, "none" if none started
        auto const run_with_path = [&](std::string const& path) {
            hpx_tune::child_output out;
            ::setenv("PATH", path.c_str(), 1);
            try
            {
                out = hpx_tune::run_program({name}, "test");
            }
            catch (std::runtime_error const&)
            {
                out.lines = {"none"};
            }
            return out.lines.empty() ? std::string("(no line)") :
                                       out.lines.front();
        };

        char const* const old_path = std::getenv("PATH");
        bool const had_path = old_path != nullptr;
        std::string const saved = had_path ? old_path : "";

        HPX_TEST_EQ(run_with_path(dir.string()), std::string("dir"));
        HPX_TEST_EQ(run_with_path(":" + dir.string()), std::string("cwd"));
        HPX_TEST_EQ(run_with_path(dir.string() + ":"), std::string("dir"));
        // only in the working directory, which isn't on the PATH
        HPX_TEST_EQ(
            run_with_path("/hpx_tune_no_such_directory"), std::string("none"));

        if (had_path)
            ::setenv("PATH", saved.c_str(), 1);
        else
            ::unsetenv("PATH");
        std::filesystem::remove(in_cwd);
        std::filesystem::remove_all(dir);
    }
#endif
}

int main(int argc, char* argv[])
{
    // the idle area with its defaults: the default scheduler, the machine's
    // whole-domain pool sizes (the parcel area, which starts localities of
    // its own, has a test of its own)
    HPX_TEST_EQ(
        run_tool(hpx::util::format("--idle --repeats 3 --output {} --report {}",
            in_quotes(default_file), in_quotes(report_file))),
        0);
    std::string const text = read_file(default_file);
    HPX_TEST_EQ(text.find("# Copyright (c) "), std::string::size_type(0));
    HPX_TEST(text.find("\n[hpx.tuning.fingerprint]\n") != std::string::npos);
    HPX_TEST(text.find("\n[hpx.idle_tuning.") != std::string::npos);
    check_report();

    // the idle area alone, with an explicit configuration and pool size
    HPX_TEST_EQ(
        run_tool("--idle --repeats 3 --configuration "
                 "local-priority-tuned-fifo:static --pool-size 2 --output " +
            in_quotes(explicit_file)),
        0);
    {
        hpx::util::section file;
        file.read(explicit_file);
        file_entries = &file;
        check_explicit_file();
        file_entries = nullptr;
    }

    // the first file through the runtime: accepted with --hpx:config
    std::string const config = "--hpx:config=" + default_file;
    std::vector<char*> args(argv, argv + argc);
    args.push_back(const_cast<char*>(config.c_str()));
    args.push_back(nullptr);
    HPX_TEST_EQ(hpx::local::init(check_with_runtime,
                    static_cast<int>(args.size() - 1), args.data()),
        0);

    // a child of an area that starts none is refused (the dispatch of
    // child.hpp, before the command line is parsed)
    HPX_TEST_NEQ(run_tool("--child=no_such_area"), 0);

    // --check: the first file holds (the idle area's check, its cases are
    // tests.unit.tools.tuners.hpx_tune_idle_end_to_end), its report has the
    // check's form; a file that doesn't exist and --check with --output fail
    HPX_TEST_EQ(run_tool(hpx::util::format("--idle --check {} --report {}",
                    in_quotes(default_file), in_quotes(check_report_file))),
        0);
    {
        std::string const json = read_file(check_report_file);
        for (char const* member :
            {R"("file": )", R"("mismatches": [)",
                R"("check": {"idle": {"checked": true, )", R"("failures": [])"})
        {
            HPX_TEST_MSG(json.find(member) != std::string::npos, member);
        }
        // the version the tool writes
        HPX_TEST(json.find(hpx::util::format(R"("file_version": "{}")",
                     hpx::tuning::file_version)) != std::string::npos);
    }
    // a file written by hand, without a fingerprint and of a version newer
    // than this HPX knows, holds as well (the runtime only warns about the
    // version, and so does the check)
    {
        std::ofstream out(hand_written_file);
        hpx::util::format_to(out,
            "[hpx.tuning]\nfile_version = {}\n\n[hpx]\n"
            "max_idle_backoff_time = 1000\n",
            hpx::tuning::file_version + 1);
    }
    HPX_TEST_EQ(run_tool("--idle --check " + in_quotes(hand_written_file)), 0);
    HPX_TEST_NEQ(run_tool("--check " +
                     in_quotes(std::string(HPX_TUNE_TEST_DIRECTORY) +
                         "/no_such_file.ini")),
        0);
    HPX_TEST_NEQ(run_tool(hpx::util::format("--check {} --output {}",
                     in_quotes(default_file), in_quotes(explicit_file))),
        0);

    test_run_program();

    return hpx::util::report_errors();
}
