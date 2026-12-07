//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Children of hpx_tune's areas. The tool's own process never starts the HPX
// runtime (the idle area measures a machine on which nothing of HPX runs); an
// area that needs a running runtime starts hpx_tune again as a child, with
// --child=<area>[:<configuration>], directly or through a launcher such as
// hpxrun.py. The child starts the runtime, measures, and writes its results
// to its standard output as lines starting with the area's prefix
// (child_line_prefix), which the parent collects; everything else the child
// or a launcher prints is ignored.

#pragma once

#include <hpx/config.hpp>

#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace hpx_tune {

    // The area this process is a child of, from --child=<area> or
    // --child=<area>:<configuration>; empty if it isn't a child. Looked at
    // before the command line is parsed, as a child's command line has HPX's
    // options too.
    std::string child_area(int argc, char* argv[]);

    // The prefix of the lines a child of the given area writes for its
    // parent: "hpx_tune_<area>:".
    std::string child_line_prefix(std::string const& area);

    // The text in double quotes, for a command line.
    std::string in_quotes(std::string const& text);

    // The text with every occurrence of what replaced by with (for launcher
    // templates).
    std::string replace_all(
        std::string text, std::string const& what, std::string const& with);

    // what a command run for an area returned
    struct child_output
    {
        // the lines that started with the area's prefix, without it
        std::vector<std::string> lines;
        // the command's exit code (124 if it ran out of time, as with the
        // timeout command)
        int exit_code = 0;
        // whether it ran out of time and was stopped
        bool timed_out = false;
        // whether its output was collected up to its end (false if the
        // collection was cut off after a stop, as a process that left the
        // command's process group still held it open)
        bool output_complete = true;
    };

    // Run a command line (a child of the given area, started directly or
    // through a launcher) and collect the lines of its standard output that
    // start with the area's prefix; on_line sees each of them as it arrives.
    //
    // A time limit greater than zero stops the command and everything it
    // started once it has run that long: on POSIX systems the command leads
    // a process group of its own, which gets SIGTERM, and SIGKILL if anything
    // of it still runs 10 seconds later (as with timeout -k 10), or as soon as
    // the command's output has ended and the command has ended; on Windows it
    // runs in a job object, which is terminated. A command that closes its
    // output and goes on running is stopped at the limit as well, and what
    // the command leaves running when it exits is stopped then. On POSIX
    // systems the group is in the background of the tool's terminal, if it
    // has one: the command reads /dev/null instead of the terminal, and
    // ignores SIGTTOU, so that it isn't stopped by reading or writing the
    // terminal. If on_line throws, the
    // command is stopped and reaped before the exception goes on (without a
    // time limit the command alone, not what it started). Throws
    // std::runtime_error if the command can't be started.
    child_output run_command(std::string const& command,
        std::string const& area,
        std::function<void(std::string const&)> const& on_line = {},
        std::chrono::seconds time_limit = std::chrono::seconds(0));

    // Start a program without a shell, from its arguments (argv[0] is the
    // program; one without a directory is looked for as execvp does on POSIX
    // systems, and by CreateProcess's own search on Windows), and collect the
    // lines of its standard output that start with the area's prefix as
    // run_command does. No argument is ever read by a shell, so none needs
    // quotes (hpx::process::execute; on Windows set_args quotes the
    // arguments as the C runtime reads them back). The child's standard
    // error is the parent's. A time limit greater than zero stops the program
    // and everything it started as in run_command. Throws std::runtime_error
    // if the program can't be started.
    child_output run_program(std::vector<std::string> const& argv,
        std::string const& area,
        std::function<void(std::string const&)> const& on_line = {},
        std::chrono::seconds time_limit = std::chrono::seconds(0));

    // The arguments that start this executable as a child of the given
    // area: <this executable> --child=<area> <args...>
    std::vector<std::string> child_arguments(
        std::string const& area, std::vector<std::string> const& args);

    // The same as a command line, each argument in quotes (for a launcher
    // template that run_command runs).
    std::string child_command(
        std::string const& area, std::vector<std::string> const& args);

    // Start this executable as a child of the given area (one locality),
    // with run_program, and return its lines for the parent. Throws
    // std::runtime_error if it can't be started or exits with an error.
    std::vector<std::string> run_child(std::string const& area,
        std::vector<std::string> const& args,
        std::function<void(std::string const&)> const& on_line = {});
}    // namespace hpx_tune
