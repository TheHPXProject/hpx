//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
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

        // the lines of a child's standard output that start with the area's
        // prefix, without it (a last line without its line end is dropped)
        std::vector<std::string> collect_lines(
            file_descriptor_source const& out, std::string const& area,
            std::function<void(std::string const&)> const& on_line)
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

            char buffer[4096];
            while (true)
            {
                std::streamsize const n = out.read(buffer, sizeof(buffer));
                if (n <= 0)
                    break;
                for (std::streamsize i = 0; i != n; ++i)
                {
                    if (buffer[i] == '\n')
                        take_line();
                    else
                        line += buffer[i];
                }
            }
            return lines;
        }

        [[noreturn]] void cannot_start(
            std::string const& area, std::string const& program)
        {
            throw std::runtime_error("hpx_tune: can't start the child of the " +
                area + " area: " + program);
        }

        // a program without a directory is looked for on the PATH
        std::string find_program(std::string const& program)
        {
            if (program.find_first_of("/\\") != std::string::npos)
                return program;
            std::string found = hpx::process::search_path(program);
            return found.empty() ? program : found;
        }

        // Starts the program exe with the given command line (an initializer
        // of hpx::process::execute), collects the prefixed lines of its
        // standard output and waits for it. Its standard error is the
        // parent's.
        template <typename CommandLine>
        child_output run(std::string const& exe,
            CommandLine const& command_line, std::string const& area,
            std::function<void(std::string const&)> const& on_line,
            std::string const& what)
        {
            hpx::process::pipe out = hpx::process::create_pipe();
            std::optional<hpx::process::child> child;
            {
                // the child's end of the pipe, closed here once it has it
                file_descriptor_sink const child_out(
                    out.sink, file_descriptor::flags::close_handle);
                try
                {
                    child.emplace(
                        hpx::process::execute(hpx::process::run_exe(exe),
                            command_line, hpx::process::bind_stdout(child_out),
                            hpx::process::throw_on_error()));
                }
                catch (std::exception const&)
                {
                    file_descriptor_source const unread(
                        out.source, file_descriptor::flags::close_handle);
                    cannot_start(area, what);
                }
            }

            child_output output;
            output.lines =
                collect_lines(file_descriptor_source(out.source,
                                  file_descriptor::flags::close_handle),
                    area, on_line);

            // on POSIX systems a child ended by a signal exits with 128 + the
            // signal's number
            hpx::error_code ec(hpx::throwmode::lightweight);
            std::optional<int> const code = hpx::process::wait_for_exit_for(
                *child, std::chrono::hours(24 * 365), ec);
            output.exit_code = code ? *code : -1;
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
        return "hpx_tune_" + area + ":";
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
        std::function<void(std::string const&)> const& on_line)
    {
        std::string const shell =
            hpx::filesystem::to_string(hpx::process::shell_path());
#if defined(_WIN32)
        // cmd.exe /s /c "..." runs what is between the first and the last
        // quote as it is
        return run(shell,
            hpx::process::set_cmd_line("cmd.exe /s /c " + in_quotes(command)),
            area, on_line, command);
#else
        std::vector<std::string> const args = {"sh", "-c", command};
        return run(shell, hpx::process::set_args(args), area, on_line, command);
#endif
    }

    child_output run_program(std::vector<std::string> const& argv,
        std::string const& area,
        std::function<void(std::string const&)> const& on_line)
    {
        if (argv.empty())
            cannot_start(area, "(no program)");
        return run(find_program(argv.front()), hpx::process::set_args(argv),
            area, on_line, argv.front());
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
            throw std::runtime_error("hpx_tune: the child of the " + area +
                " area exited with " + std::to_string(output.exit_code));
        }
        return HPX_MOVE(output.lines);
    }
}    // namespace hpx_tune
