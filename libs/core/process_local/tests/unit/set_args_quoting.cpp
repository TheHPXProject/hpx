//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::process::set_args: the child gets each argument as it was given, also
// an empty one and ones with blanks, quotes and backslashes (on Windows they
// are quoted for the command line as the C runtime reads them back). The
// child is this program, started with --print-args: it writes each of its
// further arguments on a line of its own, in brackets.

#include <hpx/modules/iostream.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

    constexpr char const* print_option = "--print-args";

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
        return result;
    }
}    // namespace

int main(int argc, char* argv[])
{
    // the child
    if (argc > 1 && std::strcmp(argv[1], print_option) == 0)
    {
        for (int i = 2; i != argc; ++i)
            std::cout << '[' << argv[i] << "]\n";
        std::cout << std::flush;
        return 0;
    }

    // raw strings, except the one with a tab (sources have no tabs)
    std::vector<std::string> const tricky = {R"(plain)", R"()", R"(a b)",
        "tab\there", R"(a"b)", R"("quoted")", R"(trailing\)", R"(a\b)",
        R"(back\"slash)", R"(two \\)", R"(C:\Program Files\x\)"};

    std::string const exe = hpx::util::get_executable_filename(argv[0]);
    std::vector<std::string> args = {exe, print_option};
    args.insert(args.end(), tricky.begin(), tricky.end());

    using hpx::iostream::file_descriptor;
    hpx::process::pipe out = hpx::process::create_pipe();
    hpx::process::process_handle child = [&] {
        hpx::iostream::file_descriptor_sink child_out(
            out.sink, file_descriptor::flags::close_handle);
        return hpx::process::execute(hpx::process::run_exe(exe),
            hpx::process::set_args(args), hpx::process::bind_stdout(child_out),
            hpx::process::inherit_env(), hpx::process::throw_on_error());
    }();

    std::string const printed = read_all(hpx::iostream::file_descriptor_source(
        out.source, file_descriptor::flags::close_handle));
    HPX_TEST_EQ(hpx::process::wait_for_exit(child), 0);

    std::string expected;
    for (std::string const& arg : tricky)
        expected += '[' + arg + "]\n";

    // the child's line ends may be \r\n on Windows
    std::string received;
    for (char const c : printed)
    {
        if (c != '\r')
            received += c;
    }
    HPX_TEST_EQ(received, expected);

    return hpx::util::report_errors();
}
