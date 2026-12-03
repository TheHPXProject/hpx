//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::components::process::redirect_stdin, redirect_stdout and
// redirect_stderr: a child process started on another locality reads the
// standard input of this one and writes to its standard output and error.
// The child is this program, started with --echo (without the HPX runtime):
// it reads a line and writes it to its standard output and error, with a
// prefix. Here std::cin, std::cout and std::cerr are string streams while the
// child runs.

#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/testing.hpp>

#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace process = hpx::components::process;

namespace {

    constexpr char const* echo_option = "--echo";

    // swaps the buffer of a standard stream for the given one while alive
    class swap_buffer
    {
    public:
        swap_buffer(std::ios& stream, std::streambuf* buffer)
          : stream_(stream)
          , old_(stream.rdbuf(buffer))
        {
        }
        ~swap_buffer()
        {
            stream_.rdbuf(old_);
        }

        swap_buffer(swap_buffer const&) = delete;
        swap_buffer& operator=(swap_buffer const&) = delete;

    private:
        std::ios& stream_;
        std::streambuf* old_;
    };

    std::string exe_path;
}    // namespace

int hpx_main()
{
    // the child runs on another locality, if there is one
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    hpx::id_type const where =
        remotes.empty() ? hpx::find_here() : remotes.front();

    std::vector<std::string> const args = {exe_path, echo_option};

    std::istringstream input("hello\n");
    std::ostringstream output;
    std::ostringstream error;
    int exit_code = -1;
    {
        swap_buffer const in(std::cin, input.rdbuf());
        swap_buffer const out(std::cout, output.rdbuf());
        swap_buffer const err(std::cerr, error.rdbuf());

        process::child c = process::execute(where, process::run_exe(exe_path),
            process::set_args(args), process::redirect_stdin(),
            process::redirect_stdout(), process::redirect_stderr(),
            process::inherit_env(), process::throw_on_error());
        c.wait();

        // returns once the child's output has been forwarded
        exit_code = c.wait_for_exit(hpx::launch::sync);
    }

    HPX_TEST_EQ(exit_code, 0);

    // line ends may be \r\n on Windows
    HPX_TEST_EQ(output.str().rfind("out:hello", 0), std::size_t(0));
    HPX_TEST_EQ(error.str().rfind("err:hello", 0), std::size_t(0));

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // the child
    if (argc > 1 && std::strcmp(argv[1], echo_option) == 0)
    {
        std::string line;
        std::getline(std::cin, line);
        std::cout << "out:" << line << std::endl;
        std::cerr << "err:" << line << std::endl;
        return 0;
    }

    exe_path = hpx::util::get_executable_filename(argv[0]);

    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
