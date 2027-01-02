//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::process::bind_stdin, bind_stdout and bind_stderr: the standard streams
// of a child process connected to pipes of this one. The child is this
// program, started with --echo: it reads a line from its standard input and
// writes it to its standard output and its standard error, with a prefix.

#include <hpx/modules/iostream.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#if defined(HPX_WINDOWS)
#include <windows.h>
#endif

namespace {

    using hpx::iostream::file_descriptor;
    using hpx::iostream::file_descriptor_sink;
    using hpx::iostream::file_descriptor_source;

    constexpr char const* echo_option = "--echo";

    // everything until the end of the pipe (the child closed its end)
    std::string read_all(file_descriptor_source const& source)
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

#if defined(HPX_WINDOWS)
    // A child with only its input and output bound gets this process's
    // standard error, also where that is a handle this process can't pass
    // on as it is (a file opened without inheritance); the handle stays
    // without inheritance here (the child gets a duplicate), so that later
    // children don't inherit it.
    void test_non_inheritable_stderr(std::string const& exe)
    {
        std::string const name = exe + ".stderr.txt";
        HANDLE const file = ::CreateFileA(name.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        HPX_TEST(file != INVALID_HANDLE_VALUE);
        if (file == INVALID_HANDLE_VALUE)
            return;

        HANDLE const saved = ::GetStdHandle(STD_ERROR_HANDLE);
        ::SetStdHandle(STD_ERROR_HANDLE, file);

        hpx::process::pipe in = hpx::process::create_pipe();
        hpx::process::pipe out = hpx::process::create_pipe();
        std::optional<hpx::process::process_handle> child;
        {
            file_descriptor_source child_in(
                in.source, file_descriptor::flags::close_handle);
            file_descriptor_sink child_out(
                out.sink, file_descriptor::flags::close_handle);
            std::vector<std::string> const args = {exe, echo_option};
            child.emplace(hpx::process::execute(hpx::process::run_exe(exe),
                hpx::process::set_args(args),
                hpx::process::bind_stdin(child_in),
                hpx::process::bind_stdout(child_out),
                hpx::process::inherit_env(), hpx::process::throw_on_error()));
        }
        ::SetStdHandle(STD_ERROR_HANDLE, saved);

        // this process's handle is as it was
        DWORD flags = 0;
        HPX_TEST(::GetHandleInformation(file, &flags) != 0);
        HPX_TEST_EQ(flags & HANDLE_FLAG_INHERIT, DWORD(0));

        {
            file_descriptor_sink to_child(
                in.sink, file_descriptor::flags::close_handle);
            std::string const line = "hello\n";
            to_child.write(
                line.data(), static_cast<std::streamsize>(line.size()));
        }
        std::string const from_out = read_all(file_descriptor_source(
            out.source, file_descriptor::flags::close_handle));
        HPX_TEST_EQ(hpx::process::wait_for_exit(*child), 0);
        ::CloseHandle(file);

        std::ifstream written(name);
        std::string const from_err((std::istreambuf_iterator<char>(written)),
            std::istreambuf_iterator<char>());
        written.close();
        std::remove(name.c_str());

        HPX_TEST_EQ(from_out.rfind("out:hello", 0), std::size_t(0));
        HPX_TEST_EQ(from_err.rfind("err:hello", 0), std::size_t(0));
    }

    // A child whose standard error is closed has none, also where it binds
    // other streams after the close: nothing reaches this process's
    // standard error (a file here).
    void test_closed_stderr(std::string const& exe)
    {
        std::string const name = exe + ".closed.txt";
        HANDLE const file = ::CreateFileA(name.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        HPX_TEST(file != INVALID_HANDLE_VALUE);
        if (file == INVALID_HANDLE_VALUE)
            return;

        HANDLE const saved = ::GetStdHandle(STD_ERROR_HANDLE);
        ::SetStdHandle(STD_ERROR_HANDLE, file);

        hpx::process::pipe in = hpx::process::create_pipe();
        hpx::process::pipe out = hpx::process::create_pipe();
        std::optional<hpx::process::process_handle> child;
        {
            file_descriptor_source child_in(
                in.source, file_descriptor::flags::close_handle);
            file_descriptor_sink child_out(
                out.sink, file_descriptor::flags::close_handle);
            std::vector<std::string> const args = {exe, echo_option};
            child.emplace(hpx::process::execute(hpx::process::run_exe(exe),
                hpx::process::set_args(args), hpx::process::close_stderr(),
                hpx::process::bind_stdin(child_in),
                hpx::process::bind_stdout(child_out),
                hpx::process::inherit_env(), hpx::process::throw_on_error()));
        }
        ::SetStdHandle(STD_ERROR_HANDLE, saved);

        {
            file_descriptor_sink to_child(
                in.sink, file_descriptor::flags::close_handle);
            std::string const line = "hello\n";
            to_child.write(
                line.data(), static_cast<std::streamsize>(line.size()));
        }
        std::string const from_out = read_all(file_descriptor_source(
            out.source, file_descriptor::flags::close_handle));
        HPX_TEST_EQ(hpx::process::wait_for_exit(*child), 0);
        ::CloseHandle(file);

        std::ifstream written(name);
        std::string const from_err((std::istreambuf_iterator<char>(written)),
            std::istreambuf_iterator<char>());
        written.close();
        std::remove(name.c_str());

        HPX_TEST_EQ(from_out.rfind("out:hello", 0), std::size_t(0));
        HPX_TEST(from_err.empty());
    }

    // A child with bound streams inherits those and no other handle: a pipe
    // end this process made inheritable meanwhile (as a launch on another
    // thread does with the pipe end it gives its child) isn't inherited, so
    // the pipe reaches its end once this process closes that end, while the
    // child still runs (it waits for its input).
    void test_inherits_own_handles_only(std::string const& exe)
    {
        hpx::process::pipe const other = hpx::process::create_pipe();
        HPX_TEST(::SetHandleInformation(other.sink, HANDLE_FLAG_INHERIT,
                     HANDLE_FLAG_INHERIT) != 0);

        hpx::process::pipe in = hpx::process::create_pipe();
        hpx::process::pipe out = hpx::process::create_pipe();
        std::optional<hpx::process::process_handle> child;
        {
            file_descriptor_source child_in(
                in.source, file_descriptor::flags::close_handle);
            file_descriptor_sink child_out(
                out.sink, file_descriptor::flags::close_handle);
            std::vector<std::string> const args = {exe, echo_option};
            child.emplace(hpx::process::execute(hpx::process::run_exe(exe),
                hpx::process::set_args(args),
                hpx::process::bind_stdin(child_in),
                hpx::process::bind_stdout(child_out),
                hpx::process::inherit_env(), hpx::process::throw_on_error()));
        }

        // the child runs (it waits for its input); with this process's end
        // closed, nothing holds the other pipe's sink, which a peek reports
        // as a broken pipe (without waiting)
        ::CloseHandle(other.sink);
        DWORD available = 0;
        BOOL const peeked = ::PeekNamedPipe(
            other.source, nullptr, 0, nullptr, &available, nullptr);
        DWORD const error = ::GetLastError();
        HPX_TEST(!peeked);
        HPX_TEST_EQ(error, DWORD(ERROR_BROKEN_PIPE));
        ::CloseHandle(other.source);

        {
            file_descriptor_sink to_child(
                in.sink, file_descriptor::flags::close_handle);
            std::string const line = "hello\n";
            to_child.write(
                line.data(), static_cast<std::streamsize>(line.size()));
        }
        std::string const from_out = read_all(file_descriptor_source(
            out.source, file_descriptor::flags::close_handle));
        HPX_TEST_EQ(hpx::process::wait_for_exit(*child), 0);
        HPX_TEST_EQ(from_out.rfind("out:hello", 0), std::size_t(0));
    }

    // An attribute list an initializer gives the child is passed on as it
    // is, together with bound streams (it isn't replaced by the executor's
    // own): its handle list, which names a handle the bound streams don't
    // have, is the one the child gets, so that handle is inherited. The
    // initializer deletes its list once the child was started, and the
    // executor doesn't delete it again.
    void test_own_attribute_list(std::string const& exe)
    {
        hpx::process::pipe const other = hpx::process::create_pipe();
        HPX_TEST(::SetHandleInformation(other.sink, HANDLE_FLAG_INHERIT,
                     HANDLE_FLAG_INHERIT) != 0);

        hpx::process::pipe in = hpx::process::create_pipe();
        hpx::process::pipe out = hpx::process::create_pipe();

        // the child's standard input and output, and the other pipe's sink
        HANDLE handles[3] = {in.source, out.sink, other.sink};
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<char> buffer(size);
        auto const list =
            reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
        HPX_TEST(::InitializeProcThreadAttributeList(list, 1, 0, &size) != 0);
        HPX_TEST(::UpdateProcThreadAttribute(list, 0,
                     PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                     sizeof(handles), nullptr, nullptr) != 0);
        bool deleted = false;

        std::optional<hpx::process::process_handle> child;
        {
            file_descriptor_source child_in(
                in.source, file_descriptor::flags::close_handle);
            file_descriptor_sink child_out(
                out.sink, file_descriptor::flags::close_handle);
            std::vector<std::string> const args = {exe, echo_option};
            child.emplace(hpx::process::execute(hpx::process::run_exe(exe),
                hpx::process::set_args(args),
                hpx::process::bind_stdin(child_in),
                hpx::process::bind_stdout(child_out),
                hpx::process::on_CreateProcess_setup([list](auto& e) {
                    e.startup_info_ex.lpAttributeList = list;
                }),
                hpx::process::on_CreateProcess_success([list, &deleted](auto&) {
                    ::DeleteProcThreadAttributeList(list);
                    deleted = true;
                }),
                hpx::process::inherit_env(), hpx::process::throw_on_error()));
        }
        HPX_TEST(deleted);

        // the child holds the other pipe's sink: with this process's end
        // closed, the pipe hasn't reached its end yet
        ::CloseHandle(other.sink);
        DWORD available = 0;
        HPX_TEST(::PeekNamedPipe(other.source, nullptr, 0, nullptr, &available,
                     nullptr) != 0);

        {
            file_descriptor_sink to_child(
                in.sink, file_descriptor::flags::close_handle);
            std::string const line = "hello\n";
            to_child.write(
                line.data(), static_cast<std::streamsize>(line.size()));
        }
        std::string const from_out = read_all(file_descriptor_source(
            out.source, file_descriptor::flags::close_handle));
        HPX_TEST_EQ(hpx::process::wait_for_exit(*child), 0);
        ::CloseHandle(other.source);
        HPX_TEST_EQ(from_out.rfind("out:hello", 0), std::size_t(0));
    }
#endif
}    // namespace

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

    std::string const exe = hpx::util::get_executable_filename(argv[0]);
    std::vector<std::string> const args = {exe, echo_option};

    hpx::process::pipe in = hpx::process::create_pipe();
    hpx::process::pipe out = hpx::process::create_pipe();
    hpx::process::pipe err = hpx::process::create_pipe();

    std::optional<hpx::process::process_handle> child;
    {
        // the child's ends, closed here once the child has them
        file_descriptor_source child_in(
            in.source, file_descriptor::flags::close_handle);
        file_descriptor_sink child_out(
            out.sink, file_descriptor::flags::close_handle);
        file_descriptor_sink child_err(
            err.sink, file_descriptor::flags::close_handle);

        child.emplace(hpx::process::execute(hpx::process::run_exe(exe),
            hpx::process::set_args(args), hpx::process::bind_stdin(child_in),
            hpx::process::bind_stdout(child_out),
            hpx::process::bind_stderr(child_err), hpx::process::inherit_env(),
            hpx::process::throw_on_error()));
    }

    {
        // one line for the child, then the end of its input
        file_descriptor_sink to_child(
            in.sink, file_descriptor::flags::close_handle);
        std::string const line = "hello\n";
        to_child.write(line.data(), static_cast<std::streamsize>(line.size()));
    }

    std::string const from_out = read_all(file_descriptor_source(
        out.source, file_descriptor::flags::close_handle));
    std::string const from_err = read_all(file_descriptor_source(
        err.source, file_descriptor::flags::close_handle));

    HPX_TEST_EQ(hpx::process::wait_for_exit(*child), 0);

    // line ends may be \r\n on Windows
    HPX_TEST_EQ(from_out.rfind("out:hello", 0), std::size_t(0));
    HPX_TEST_EQ(from_err.rfind("err:hello", 0), std::size_t(0));

#if defined(HPX_WINDOWS)
    test_non_inheritable_stderr(exe);
    test_closed_stderr(exe);
    test_inherits_own_handles_only(exe);
    test_own_attribute_list(exe);
#endif

    return hpx::util::report_errors();
}
