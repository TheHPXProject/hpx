//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The forwarding of redirected standard streams (redirect_stdin,
// redirect_stdout) of a child started on another locality, in the cases that
// end it:
//
// - output larger than a pipe holds arrives completely and in order, and
//   waiting for the child's exit returns after all of it has arrived;
// - two overlapping waits for a child's exit both get its exit code, and
//   neither returns while its output is held back on its way;
// - a child that exits without reading its input ends while the read of this
//   locality's standard input still waits; its exit code and its output are
//   kept;
// - a line of this locality's standard input that arrives after a child has
//   exited (also while that child's forwarding still asks for it) goes to the
//   next child redirecting its input;
// - a child terminated while it waits for input ends, and waiting for its
//   exit returns;
// - the standard streams of a child that aren't redirected are those of its
//   locality's process, usable in the child;
// - a last line without its line end, read when std::cin throws at its end
//   (eofbit in its exception mask), reaches the next child.
//
// std::cin is a stream that has nothing to read (as a terminal nobody types
// into) but the lines the test gives it, until the test ends it. The child is
// this program, started with --bulk, --check-streams, --echo, --exit or
// --wait (without the runtime). redirect_force_disconnect checks a shutdown
// while the read of std::cin still waits.

#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/testing.hpp>

#include "redirect_test_helpers.hpp"

#include <chrono>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#endif

namespace process = hpx::components::process;

namespace {

    // whether this process's standard input and error are usable, as text
    std::string std_streams_usable()
    {
#if defined(_WIN32)
        auto const usable = [](DWORD which) {
            HANDLE const h = ::GetStdHandle(which);
            if (h == nullptr || h == INVALID_HANDLE_VALUE)
                return false;
            ::SetLastError(NO_ERROR);
            return ::GetFileType(h) != FILE_TYPE_UNKNOWN ||
                ::GetLastError() == NO_ERROR;
        };
        bool const in = usable(STD_INPUT_HANDLE);
        bool const err = usable(STD_ERROR_HANDLE);
#else
        bool const in = ::fcntl(0, F_GETFD) != -1;
        bool const err = ::fcntl(2, F_GETFD) != -1;
#endif
        return std::string("stdin:") + (in ? "1" : "0") +
            " stderr:" + (err ? "1" : "0");
    }
}    // namespace

// what the process of the child's locality has (its children get these
// streams unless they are redirected)
HPX_PLAIN_ACTION(std_streams_usable, std_streams_usable_action)

namespace {

    constexpr char const* bulk_option = "--bulk";
    constexpr char const* check_streams_option = "--check-streams";
    constexpr char const* echo_option = "--echo";
    constexpr char const* exit_option = "--exit";
    constexpr char const* wait_option = "--wait";

    constexpr int exit_code_of_exit = 3;

    // the output of --bulk: about 1 MB, more than a pipe holds
    std::string bulk_text()
    {
        std::string text;
        for (int i = 0; i != 20000; ++i)
        {
            text += "line " + std::to_string(i) +
                " of the bulk output of the child process\n";
        }
        return text;
    }

    std::string exe_path;
    // never destroyed: the read of std::cin may still wait in it at exit
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    redirect_test::gated_buffer& input = *new redirect_test::gated_buffer;

    hpx::id_type child_locality()
    {
        std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
        return remotes.empty() ? hpx::find_here() : remotes.front();
    }

    double seconds_since(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start)
            .count();
    }

    void test_bulk_output()
    {
        redirect_test::collecting_buffer output;
        int exit_code = -1;
        {
            redirect_test::swap_buffer const out(std::cout, &output);
            process::child c =
                process::execute(child_locality(), process::run_exe(exe_path),
                    process::set_args(
                        std::vector<std::string>{exe_path, bulk_option}),
                    process::redirect_stdout(), process::inherit_env(),
                    process::throw_on_error());
            c.wait();
            exit_code =
                redirect_test::exit_code_within(c, std::chrono::seconds(60))
                    .value_or(-1);
        }

        HPX_TEST_EQ(exit_code, 0);
        std::string const received = redirect_test::without_cr(output.text());
        std::string const expected = bulk_text();
        HPX_TEST_EQ(received.size(), expected.size());
        HPX_TEST(received == expected);
    }

    void test_overlapping_waits()
    {
        // two waits for the same child: both get its exit code, and neither
        // returns before its output has been written here (held back until
        // the test lets it through)
        redirect_test::collecting_buffer output;
        output.close_gate();
        {
            redirect_test::swap_buffer const out(std::cout, &output);
            process::child c =
                process::execute(child_locality(), process::run_exe(exe_path),
                    process::set_args(
                        std::vector<std::string>{exe_path, exit_option}),
                    process::redirect_stdout(), process::inherit_env(),
                    process::throw_on_error());
            c.wait();

            hpx::future<int> first = c.wait_for_exit();
            hpx::future<int> second = c.wait_for_exit();

            // the child exits at once (its output fits into the pipe), but
            // its output can't be written yet
            hpx::this_thread::sleep_for(std::chrono::seconds(1));
            HPX_TEST(!first.is_ready());
            HPX_TEST(!second.is_ready());
            output.open_gate();

            for (hpx::future<int>* wait : {&first, &second})
            {
                if (wait->wait_for(std::chrono::seconds(60)) ==
                    hpx::future_status::timeout)
                {
                    HPX_TEST(false);
                    redirect_test::exit_code_within(c, std::chrono::seconds(0));
                    return;
                }
                // the output was there when this wait returned
                bool const written = output.contains("bye");
                HPX_TEST_EQ(wait->get(), exit_code_of_exit);
                HPX_TEST(written);
            }
        }
    }

    void test_exit_without_reading_input()
    {
        redirect_test::collecting_buffer output;
        int exit_code = -1;
        double took = 0.0;
        {
            redirect_test::swap_buffer const out(std::cout, &output);
            process::child c =
                process::execute(child_locality(), process::run_exe(exe_path),
                    process::set_args(
                        std::vector<std::string>{exe_path, exit_option}),
                    process::redirect_stdin(), process::redirect_stdout(),
                    process::inherit_env(), process::throw_on_error());
            c.wait();

            auto const start = std::chrono::steady_clock::now();
            exit_code =
                redirect_test::exit_code_within(c, std::chrono::seconds(60))
                    .value_or(-1);
            took = seconds_since(start);
        }

        std::cout << "exit without reading the input: " << took << " s"
                  << std::endl;
        HPX_TEST_EQ(exit_code, exit_code_of_exit);
        HPX_TEST(output.contains("bye"));
        HPX_TEST_LT(took, 30.0);
    }

    // starts a child that echoes a line of its input, runs it to its end:
    // its exit code and its output
    std::pair<int, std::string> run_echo()
    {
        redirect_test::collecting_buffer output;
        int exit_code = -1;
        {
            redirect_test::swap_buffer const out(std::cout, &output);
            process::child c =
                process::execute(child_locality(), process::run_exe(exe_path),
                    process::set_args(
                        std::vector<std::string>{exe_path, echo_option}),
                    process::redirect_stdin(), process::redirect_stdout(),
                    process::inherit_env(), process::throw_on_error());
            c.wait();
            exit_code =
                redirect_test::exit_code_within(c, std::chrono::seconds(60))
                    .value_or(-1);
        }
        return {exit_code, redirect_test::without_cr(output.text())};
    }

    void test_line_kept_for_next_child()
    {
        // a child exits without reading its input; its forwarding may still
        // ask for a line when the line arrives
        {
            process::child c =
                process::execute(child_locality(), process::run_exe(exe_path),
                    process::set_args(
                        std::vector<std::string>{exe_path, exit_option}),
                    process::redirect_stdin(), process::inherit_env(),
                    process::throw_on_error());
            c.wait();
            HPX_TEST_EQ(
                redirect_test::exit_code_within(c, std::chrono::seconds(60))
                    .value_or(-1),
                exit_code_of_exit);
        }
        input.release("hello\n");

        // the next child gets it
        auto const [exit_code, output] = run_echo();
        HPX_TEST_EQ(exit_code, 0);
        HPX_TEST_EQ(output, std::string("got:hello\n"));
    }

    void test_terminate_while_waiting_for_input()
    {
        redirect_test::collecting_buffer output;
        double took = 0.0;
        {
            redirect_test::swap_buffer const out(std::cout, &output);
            process::child c =
                process::execute(child_locality(), process::run_exe(exe_path),
                    process::set_args(
                        std::vector<std::string>{exe_path, wait_option}),
                    process::redirect_stdin(), process::redirect_stdout(),
                    process::inherit_env(), process::throw_on_error());
            c.wait();

            // its output arrives while it waits for its input
            HPX_TEST(output.wait_for("started"));

            auto const start = std::chrono::steady_clock::now();
            c.terminate(hpx::launch::sync);
            HPX_TEST(
                redirect_test::exit_code_within(c, std::chrono::seconds(60))
                    .has_value());
            took = seconds_since(start);
        }

        std::cout << "terminated while waiting for input: " << took << " s"
                  << std::endl;
        HPX_TEST_LT(took, 30.0);
    }

    void test_unredirected_streams()
    {
        // only the output is redirected: the child's input and error are
        // those of its locality's process
        hpx::id_type const where = child_locality();
        std::string const expected =
            hpx::sync<std_streams_usable_action>(where);

        redirect_test::collecting_buffer output;
        int exit_code = -1;
        {
            redirect_test::swap_buffer const out(std::cout, &output);
            process::child c = process::execute(where,
                process::run_exe(exe_path),
                process::set_args(
                    std::vector<std::string>{exe_path, check_streams_option}),
                process::redirect_stdout(), process::inherit_env(),
                process::throw_on_error());
            c.wait();
            exit_code =
                redirect_test::exit_code_within(c, std::chrono::seconds(60))
                    .value_or(-1);
        }

        std::cout << "the child's streams: " << output.text()
                  << "its locality's: " << expected << std::endl;
        HPX_TEST_EQ(exit_code, 0);
        HPX_TEST_EQ(redirect_test::without_cr(output.text()), expected + "\n");
    }

    void test_last_line_at_end()
    {
        // std::cin throws at its end (see hpx_main) after the last line,
        // which has no line end
        input.release("tail");
        input.close();

        auto const [exit_code, output] = run_echo();
        HPX_TEST_EQ(exit_code, 0);
        HPX_TEST_EQ(output, std::string("got:tail\n"));
    }
}    // namespace

int hpx_main()
{
    // for the rest of the program: the read the forwarding starts waits for
    // the lines the test gives it, and throws at the end of the input
    std::cin.exceptions(std::ios::eofbit);
    std::cin.rdbuf(&input);

    test_bulk_output();
    test_overlapping_waits();
    test_exit_without_reading_input();
    test_line_kept_for_next_child();
    test_terminate_while_waiting_for_input();
    test_unredirected_streams();
    test_last_line_at_end();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // the child
    if (argc > 1 && std::strcmp(argv[1], check_streams_option) == 0)
    {
        std::cout << std_streams_usable() << std::endl;
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], bulk_option) == 0)
    {
        std::cout << bulk_text() << std::flush;
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], echo_option) == 0)
    {
        std::string line;
        std::getline(std::cin, line);
        std::cout << "got:" << line << std::endl;
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], exit_option) == 0)
    {
        std::cout << "bye" << std::endl;
        return exit_code_of_exit;
    }
    if (argc > 1 && std::strcmp(argv[1], wait_option) == 0)
    {
        std::cout << "started" << std::endl;
        std::string line;
        while (std::getline(std::cin, line))
        {
        }
        return 0;
    }

    exe_path = hpx::util::get_executable_filename(argv[0]);

    auto const start = std::chrono::steady_clock::now();
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    std::cout << "the runtime ran for " << seconds_since(start) << " s"
              << std::endl;
    return hpx::util::report_errors();
}
