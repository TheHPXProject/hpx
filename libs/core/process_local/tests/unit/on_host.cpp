//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::process::on_host: the launcher gets the program, its arguments, its
// environment and its directory as one command. The launcher is this program,
// started with --launcher: it runs the command on this machine (on Windows,
// which has no POSIX shell, it prints the command). The program run by it is
// this one as well, started with --report: it prints what it was given.

#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/iostream.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <string>
#include <type_traits>
#include <vector>

#if !defined(HPX_WINDOWS)
#include <stdlib.h>
#include <unistd.h>
#endif

namespace process = hpx::process;

namespace {

    constexpr int report_exit_code = 3;

    // any exit code but 0 (shells differ in the ones for their errors)
    constexpr int any_failure = -1;

    std::string get_variable(char const* name)
    {
        char const* const value = std::getenv(name);
        return value != nullptr ? value : "<not set>";
    }

    // what the program was given
    int report(std::vector<std::string> const& args)
    {
        std::cout << "host=" << get_variable("HPX_TEST_HOST") << '\n'
                  << "input=" << get_variable("HPX_TEST_INPUT") << '\n'
                  << "variable=" << get_variable("HPX_TEST_VARIABLE") << '\n'
                  << "directory="
                  << hpx::filesystem::to_string(hpx::filesystem::current_path())
                  << '\n';
        std::for_each(args.begin(), args.end(),
            [](std::string const& arg) { std::cout << '[' << arg << "]\n"; });
        if (get_variable("HPX_TEST_INPUT") == "yes")
        {
            std::string line;
            std::getline(std::cin, line);
            std::cout << "line=" << line << '\n';
        }
        std::cout << std::flush;
        return report_exit_code;
    }

    // the arguments: the host and the command
    int launch([[maybe_unused]] bool has_input, std::string const& host,
        std::string const& command)
    {
#if defined(HPX_WINDOWS)
        std::cout << host << '|' << command << std::flush;
        return report_exit_code;
#else
        ::setenv("HPX_TEST_HOST", host.c_str(), 1);
        ::setenv("HPX_TEST_INPUT", has_input ? "yes" : "no", 1);
        ::execl("/bin/sh", "sh", "-c", command.c_str(),
            static_cast<char*>(nullptr));
        return EXIT_FAILURE;
#endif
    }

    std::string read_all(hpx::iostream::file_descriptor_source const& source)
    {
        std::string result;
        char buffer[256];
        while (true)
        {
            std::streamsize const n = source.read(buffer, sizeof(buffer));
            if (n <= 0)
                break;
            result.append(buffer, static_cast<std::size_t>(n));
        }
        std::erase(result, '\r');
        return result;
    }

    // starts a child and returns what it printed
    template <typename... Initializers>
    std::string run(int exit_code, Initializers const&... initializers)
    {
        using hpx::iostream::file_descriptor;
        process::pipe const out = process::create_pipe();
        process::process_handle const child = [&] {
            hpx::iostream::file_descriptor_sink const child_out(
                out.sink, file_descriptor::flags::close_handle);
            return process::execute(initializers...,
                process::bind_stdout(child_out), process::throw_on_error());
        }();
        std::string result = read_all(hpx::iostream::file_descriptor_source(
            out.source, file_descriptor::flags::close_handle));
        int const code = process::wait_for_exit(child);
        if (exit_code == any_failure)
            HPX_TEST_NEQ(code, 0);
        else
            HPX_TEST_EQ(code, exit_code);
        return result;
    }

    template <typename... Initializers>
    bool fails(Initializers const&... initializers)
    {
        try
        {
            process::execute(initializers..., process::throw_on_error());
        }
        catch (hpx::exception const&)
        {
            return true;
        }
        return false;
    }

    process::remote_launcher test_launcher(std::string const& exe)
    {
        return process::remote_launcher(
            {exe, "--launcher", "{host}"}, {"--no-input"});
    }

    void test_command_lines()
    {
        using strings = std::vector<std::string>;

        HPX_TEST(process::ssh().command_line("node1", true) ==
            strings({"ssh", "-T", "-oBatchMode=yes", "-oServerAliveInterval=30",
                "--", "node1"}));

        // the options in a string, one by one, and in a vector
        strings const with_port = {"ssh", "-n", "-p", "2222", "-T",
            "-oBatchMode=yes", "-oServerAliveInterval=30", "--", "node1"};
        HPX_TEST(
            process::ssh("-p 2222").command_line("node1", false) == with_port);
        HPX_TEST(process::ssh({"-p", "2222"}).command_line("node1", false) ==
            with_port);
        HPX_TEST(
            process::ssh(strings{"-p", "2222"}).command_line("node1", false) ==
            with_port);

        HPX_TEST(process::srun("--exclusive").command_line("node1", false) ==
            strings(
                {"srun", "--input=none", "--nodes=1", "--ntasks=1", "--overlap",
                    "--exclusive", "--nodelist=node1", "/bin/sh", "-c"}));

        // the host is added at the end if its place isn't given
        HPX_TEST(process::launcher_command(R"(launch "a b")")
                     .command_line("node1", true) ==
            strings({"launch", "a b", "node1"}));
        HPX_TEST(process::launcher_command("launch --on={host}:{host} -c")
                     .command_line("node1", true) ==
            strings({"launch", "--on=node1:node1", "-c"}));

        // not the name of a host, no launcher
        HPX_TEST_THROW(process::ssh().command_line("", true), hpx::exception);
        HPX_TEST_THROW(process::ssh().command_line("-oProxyCommand=x", true),
            hpx::exception);
        HPX_TEST_THROW(process::launcher_command(""), hpx::exception);
    }

#if defined(HPX_WINDOWS)
    void test_launch(std::string const& exe)
    {
        auto const on_host = process::on_host("node1", test_launcher(exe));
        std::string const printed = run(report_exit_code, on_host,
            process::run_exe("/bin/program"),
            process::set_args(
                std::vector<std::string>{"program", "a b", "it's", "\"$x\""}),
            process::set_env(std::vector<std::string>{"NAME=some value"}),
            process::start_in_dir("/some dir"));
        HPX_TEST_EQ(printed,
            std::string(R"(node1|cd -- '/some dir' && exec env -- )"
                        R"('NAME=some value' /bin/sh -c 'exec "$@"' sh )"
                        R"('/bin/program' 'a b' 'it'\''s' '"$x"')"));
    }
#else
    void test_launch(std::string const& exe)
    {
        // raw strings, except the ones with a tab or a line end
        std::vector<std::string> const tricky = {R"(plain)", R"()", R"(a b)",
            "tab\there", "line\nend", R"(it's)", R"(''')", R"(a"b)", R"($HOME)",
            R"(`id`)", R"(*)", R"(a;b)", R"(a&b|c>d)", R"(!x)", R"(trailing\)",
            R"(a=b)", R"(--option)"};
        std::vector<std::string> args = {exe, "--report"};
        args.insert(args.end(), tricky.begin(), tricky.end());

        std::string printed_args;
        std::for_each(tricky.begin(), tricky.end(),
            [&](std::string const& a) { printed_args += '[' + a + "]\n"; });

        auto const on_host = process::on_host("node1", test_launcher(exe));
        auto const run_exe = process::run_exe(exe);
        auto const set_args = process::set_args(args);
        auto const set_env = process::set_env(
            std::vector<std::string>{"HPX_TEST_VARIABLE=it's $HOME"});
        auto const in_dir = process::start_in_dir("/usr/bin");

        // the order of the initializers doesn't matter
        std::string const expected =
            "host=node1\ninput=no\nvariable=it's $HOME\ndirectory=/usr/bin\n" +
            printed_args;
        HPX_TEST_EQ(
            run(report_exit_code, on_host, run_exe, set_args, set_env, in_dir),
            expected);
        HPX_TEST_EQ(
            run(report_exit_code, in_dir, set_env, set_args, run_exe, on_host),
            expected);

        // neither an environment nor a directory, the one of this process
        // isn't sent
        std::string const directory =
            hpx::filesystem::to_string(hpx::filesystem::current_path());
        HPX_TEST_EQ(run(report_exit_code, on_host, run_exe, set_args,
                        process::inherit_env()),
            "host=node1\ninput=no\nvariable=<not set>\ndirectory=" + directory +
                '\n' + printed_args);

        // a program found on the other host
        HPX_TEST_EQ(run(0, on_host, process::run_exe_from_path("sh"),
                        process::set_args(std::vector<std::string>{
                            "sh", "-c", "echo found"})),
            std::string("found\n"));

        // neither a variable nor a program is an option
        HPX_TEST_EQ(
            run(0, on_host, process::run_exe("/bin/echo"),
                process::set_args(std::vector<std::string>{"echo", "variable"}),
                process::set_env(std::vector<std::string>{"-X=1"})),
            std::string("variable\n"));

        // a command longer than the stack of an HPX thread
        std::string const quotes(25000, '\'');
        HPX_TEST_EQ(
            run(0, on_host, process::run_exe("/bin/echo"),
                process::set_args(std::vector<std::string>{"echo", quotes})),
            quotes + '\n');

        // a directory that doesn't exist on the other host
        std::string const missing = "/this/path/does/not/exist/hpx-on-host";
        HPX_TEST(run(any_failure, on_host, process::run_exe("/bin/echo"),
            process::start_in_dir(missing))
                .empty());

        // the launcher can't be started, there is no program
        HPX_TEST(
            fails(process::on_host("node1", process::launcher_command(missing)),
                run_exe, set_args));
        HPX_TEST(fails(on_host));
    }

    void test_input(std::string const& exe)
    {
        using hpx::iostream::file_descriptor;
        process::pipe const in = process::create_pipe();
        hpx::iostream::file_descriptor_source const child_in(
            in.source, file_descriptor::flags::close_handle);
        {
            hpx::iostream::file_descriptor_sink const sink(
                in.sink, file_descriptor::flags::close_handle);
            std::string const line = "some input\n";
            HPX_TEST_EQ(sink.write(line.data(),
                            static_cast<std::streamsize>(line.size())),
                static_cast<std::streamsize>(line.size()));
        }

        std::string const printed =
            run(report_exit_code, process::on_host("node1", test_launcher(exe)),
                process::run_exe(exe),
                process::set_args(std::vector<std::string>{exe, "--report"}),
                process::bind_stdin(child_in));
        HPX_TEST(printed.find("input=yes\n") != std::string::npos);
        HPX_TEST(printed.find("line=some input\n") != std::string::npos);
    }

    // the process component sends the initializers to other localities
    void test_serialization(std::string const& exe)
    {
        auto const original = process::on_host("node1", test_launcher(exe));
        std::vector<char> buffer;
        {
            hpx::serialization::output_archive archive(buffer);
            archive << original;
        }
        std::decay_t<decltype(original)> received;
        {
            hpx::serialization::input_archive archive(buffer);
            archive >> received;
        }
        HPX_TEST_EQ(
            run(0, received, process::run_exe("/bin/echo"),
                process::set_args(std::vector<std::string>{"echo", "sent"})),
            std::string("sent\n"));
    }
#endif
}    // namespace

int main(int argc, char* argv[])
{
    std::vector<std::string> const args(argv + 1, argv + argc);
    if (!args.empty() && args.front() == "--report")
        return report({args.begin() + 1, args.end()});
    if (auto const it = std::find(args.begin(), args.end(), "--launcher");
        std::distance(it, args.end()) == 3)
    {
        return launch(it == args.begin(), it[1], it[2]);
    }

    std::string const exe = hpx::util::get_executable_filename(argv[0]);
    test_command_lines();
    test_launch(exe);
#if !defined(HPX_WINDOWS)
    test_input(exe);
    test_serialization(exe);
#endif

    return hpx::util::report_errors();
}
