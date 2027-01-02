//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/iostream.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>

#include "child.hpp"

#include <chrono>
#include <cstddef>
#include <exception>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace hpx_tune {

    namespace {

        constexpr char child_option[] = "--child=";

        using hpx::iostream::file_descriptor;
        using hpx::iostream::file_descriptor_sink;
        using hpx::iostream::file_descriptor_source;

        // The lines of a child's standard output that start with the area's
        // prefix, without it (a last line without its line end is dropped),
        // until the end of the pipe, or until give_up says so (a process that
        // left the child's process group may keep the pipe open after the
        // child was stopped). After give_up what is in the pipe is still
        // taken, up to its end if that comes now, and complete says whether
        // the end was reached.
        std::vector<std::string> collect_lines(
            file_descriptor_source const& out, std::string const& area,
            std::function<void(std::string const&)> const& on_line,
            std::function<bool()> const& give_up, bool& complete)
        {
            std::string const prefix = child_line_prefix(area);
            std::vector<std::string> lines;
            std::string line;

            auto const take_line = [&]() {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                std::string::size_type const at = line.find(prefix);
                if (at != std::string::npos)
                {
                    lines.push_back(line.substr(at + prefix.size()));
                    if (on_line)
                        on_line(lines.back());
                }
                line.clear();
            };

            // after give_up: the reads that may still take what is in the
            // pipe, and those that may find nothing before its end shows
            // (bounded, as a process that left the group may go on writing)
            int reads_left = 64;
            int quiet_reads_left = 3;

            char buffer[4096];
            complete = false;
            while (true)
            {
                // also checked while data comes: a process that left the
                // child's process group may go on writing
                bool const giving_up = give_up();
                std::optional<std::size_t> const n =
                    hpx::process::read_pipe(out.handle(), buffer,
                        sizeof(buffer), std::chrono::milliseconds(100));
                if (!n)
                {
                    // nothing came for a while
                    if (giving_up && --quiet_reads_left == 0)
                        break;
                    continue;
                }
                if (*n == 0)
                {
                    complete = true;
                    break;
                }
                for (std::size_t i = 0; i != *n; ++i)
                {
                    if (buffer[i] == '\n')
                        take_line();
                    else
                        line += buffer[i];
                }
                if (giving_up && --reads_left == 0)
                    break;
            }
            return lines;
        }

        [[noreturn]] void cannot_start(
            std::string const& area, std::string const& program)
        {
            throw std::runtime_error(hpx::util::format(
                "hpx_tune: can't start the child of the {} area: {}", area,
                program));
        }

        // the exit code of a child that ran out of time (as with the timeout
        // command)
        constexpr int timed_out_exit_code = 124;

        // Starts a child with the given initializers of hpx::process::execute
        // (the program and its command line), collects the prefixed lines of
        // its standard output and waits for it. With a time limit (greater
        // than zero) the child and everything it starts run in a process
        // group, which is stopped at the limit (hpx::process::time_limit).
        // Its standard error is the parent's.
        template <typename... Initializers>
        child_output run(std::string const& area,
            std::function<void(std::string const&)> const& on_line,
            std::string const& what, std::chrono::seconds time_limit,
            Initializers const&... initializers)
        {
            std::optional<hpx::process::process_group> group;
            hpx::process::pipe out = hpx::process::create_pipe();
            // this process's end of the pipe, closed on every way out
            file_descriptor_source const output_end(
                out.source, file_descriptor::flags::close_handle);
            std::optional<hpx::process::process_handle> child;
            {
                // the child's end of the pipe, closed here once it has it
                file_descriptor_sink const child_out(
                    out.sink, file_descriptor::flags::close_handle);
                auto const start = [&](auto const&... more) {
                    child.emplace(hpx::process::execute(initializers...,
                        more..., hpx::process::bind_stdout(child_out),
                        // the child gets this process's environment (on
                        // POSIX systems it has none otherwise: no PATH, no
                        // LD_LIBRARY_PATH, no SLURM_ variables)
                        hpx::process::inherit_env(),
                        hpx::process::throw_on_error()));
                };
                try
                {
                    if (time_limit.count() > 0)
                    {
                        group.emplace();
                        start(hpx::process::start_in_group(*group));
                    }
                    else
                    {
                        start();
                    }
                }
                catch (std::exception const&)
                {
                    cannot_start(area, what);
                }
            }

            child_output output;
            try
            {
                std::optional<hpx::process::time_limit> limit;
                if (group)
                    limit.emplace(*group, time_limit);

                // after a stop, what still holds the output open left the
                // group: the output is taken as it is
                output.lines = collect_lines(
                    output_end, area, on_line,
                    [&limit]() { return limit && limit->grace_over(); },
                    output.output_complete);

                // the time limit is done before the child is collected (on
                // POSIX systems its group can be signaled until then), and
                // what the child left running in its group is stopped: it
                // would overlap what runs next
                hpx::process::wait_until_exited(*child);
                output.timed_out = limit && limit->finish();
                if (group)
                    group->kill();
            }
            catch (...)
            {
                // the child (with a limit everything it started) is stopped
                // and collected
                hpx::error_code ec(hpx::throwmode::lightweight);
                if (group)
                    group->kill();
                else
                    hpx::process::terminate(*child, ec);
                hpx::process::wait_for_exit(*child, ec);
                throw;
            }

            // on POSIX systems a child ended by a signal exits with 128 + the
            // signal's number
            hpx::error_code ec(hpx::throwmode::lightweight);
            int const code = hpx::process::wait_for_exit(*child, ec);
            output.exit_code =
                output.timed_out ? timed_out_exit_code : (ec ? -1 : code);
            return output;
        }
    }    // namespace

    std::string child_area(int argc, char* argv[])
    {
        constexpr std::size_t length = sizeof(child_option) - 1;
        for (int i = 1; i < argc; ++i)
        {
            std::string const arg = argv[i];
            if (arg.compare(0, length, child_option) == 0)
                return arg.substr(length, arg.find(':') - length);
        }
        return {};
    }

    std::string child_line_prefix(std::string const& area)
    {
        return hpx::util::format("hpx_tune_{}:", area);
    }

    std::string in_quotes(std::string const& text)
    {
        return '"' + text + '"';
    }

    std::string replace_all(
        std::string text, std::string const& what, std::string const& with)
    {
        for (std::size_t pos = text.find(what); pos != std::string::npos;
            pos = text.find(what, pos + with.size()))
        {
            text.replace(pos, what.size(), with);
        }
        return text;
    }

    child_output run_command(std::string const& command,
        std::string const& area,
        std::function<void(std::string const&)> const& on_line,
        std::chrono::seconds time_limit)
    {
        auto const shell = hpx::process::run_exe(
            hpx::filesystem::to_string(hpx::process::shell_path()));
#if defined(_WIN32)
        // cmd.exe /s /c "..." runs what is between the first and the last
        // quote as it is
        return run(area, on_line, command, time_limit, shell,
            hpx::process::set_cmd_line("cmd.exe /s /c " + in_quotes(command)));
#else
        std::vector<std::string> const args = {"sh", "-c", command};
        return run(area, on_line, command, time_limit, shell,
            hpx::process::set_args(args));
#endif
    }

    child_output run_program(std::vector<std::string> const& argv,
        std::string const& area,
        std::function<void(std::string const&)> const& on_line,
        std::chrono::seconds time_limit)
    {
        if (argv.empty())
            cannot_start(area, "(no program)");
        // found as the system finds a program given by name (execvp,
        // CreateProcess); one that isn't found isn't started
        return run(area, on_line, argv.front(), time_limit,
            hpx::process::run_exe_from_path(argv.front()),
            hpx::process::set_args(argv));
    }

    std::vector<std::string> child_arguments(
        std::string const& area, std::vector<std::string> const& args)
    {
        std::vector<std::string> argv = {
            hpx::util::get_executable_filename(), child_option + area};
        argv.insert(argv.end(), args.begin(), args.end());
        return argv;
    }

    std::string child_command(
        std::string const& area, std::vector<std::string> const& args)
    {
        std::vector<std::string> const argv = child_arguments(area, args);
        std::string command = in_quotes(argv[0]);
        for (std::size_t i = 1; i != argv.size(); ++i)
            command += " " + in_quotes(argv[i]);
        return command;
    }

    std::vector<std::string> run_child(std::string const& area,
        std::vector<std::string> const& args,
        std::function<void(std::string const&)> const& on_line)
    {
        child_output output =
            run_program(child_arguments(area, args), area, on_line);
        if (output.exit_code != 0)
        {
            throw std::runtime_error(
                hpx::util::format("hpx_tune: the child of the {} area exited "
                                  "with {}",
                    area, output.exit_code));
        }
        return HPX_MOVE(output.lines);
    }
}    // namespace hpx_tune
