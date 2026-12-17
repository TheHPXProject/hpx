//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/process_local/detail/remote_command.hpp>
#include <hpx/process_local/remote_launcher.hpp>
#include <hpx/process_local/windows/initializers/initializer_base.hpp>
#include <hpx/process_local/windows/initializers/set_args.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#endif

namespace hpx::process::windows::initializers {

    // Runs the program on another host, which has a POSIX shell: the launcher
    // is started instead, which gets the program, its arguments, its
    // environment and its working directory as one command.
    HPX_CXX_CORE_EXPORT class on_host_ : public initializer_base
    {
        // the strings of an environment block, which an empty one ends
        static std::vector<std::string> split_environment(char const* env)
        {
            std::vector<std::string> result;
            while (env != nullptr && *env != '\0')
            {
                result.emplace_back(env);
                env += result.back().size() + 1;
            }
            return result;
        }

    public:
        on_host_() = default;

        explicit on_host_(std::string host, remote_launcher launcher)
          : host_(HPX_MOVE(host))
          , launcher_(HPX_MOVE(launcher))
        {
        }

        std::string const& host() const noexcept
        {
            return host_;
        }

        // once all initializers have set up what to run
        template <typename WindowsExecutor>
        void on_CreateProcess_prepare(WindowsExecutor& e) const
        {
            std::vector<std::string> args;
            if (e.cmd_line != nullptr)
                args = hpx::program_options::split_winmain(e.cmd_line);

            // (the first argument is the program's name)
            std::string program;
            if (!args.empty())
            {
                program = args.front();
                args.erase(args.begin());
            }
            if (e.exe != nullptr && !e.search_exe)
                program = e.exe;
            if (program.empty())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::process::on_host", "there is no program to run");
            }
            if (e.env != nullptr &&
                (e.creation_flags & CREATE_UNICODE_ENVIRONMENT) != 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::process::on_host",
                    "an environment of wide strings isn't supported");
            }

            std::string command;
            hpx::process::detail::write_remote_command(
                std::back_inserter(command), e.work_dir,
                split_environment(static_cast<char const*>(e.env)), program,
                args);

            // the launcher may read the standard input only if it was
            // connected to something for the program
            bool const has_input = e.startup_info.hStdInput != nullptr &&
                e.startup_info.hStdInput != INVALID_HANDLE_VALUE;
            std::vector<std::string> launcher_args =
                launcher_.command_line(host_, has_input);
            launcher_args.push_back(HPX_MOVE(command));

            // CreateProcess looks for the launcher
            launcher_args_ = set_args_<std::vector<std::string>>(launcher_args);
            launcher_args_.on_CreateProcess_setup(e);
            e.search_exe = true;
            e.env = nullptr;
            e.creation_flags &= ~DWORD(CREATE_UNICODE_ENVIRONMENT);
            e.work_dir = nullptr;
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // clang-format off
            ar & host_ & launcher_;
            // clang-format on
        }

        std::string host_;
        remote_launcher launcher_;

        // the launcher's command line while it is started
        mutable set_args_<std::vector<std::string>> launcher_args_;
    };

    HPX_CXX_CORE_EXPORT inline on_host_ on_host(
        std::string host, remote_launcher launcher = ssh())
    {
        return on_host_(HPX_MOVE(host), HPX_MOVE(launcher));
    }
}    // namespace hpx::process::windows::initializers

#endif
