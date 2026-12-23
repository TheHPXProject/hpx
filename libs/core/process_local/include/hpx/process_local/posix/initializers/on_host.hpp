//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/debugging.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/serialization.hpp>

#include <hpx/process_local/detail/remote_command.hpp>
#include <hpx/process_local/posix/initializers/initializer_base.hpp>
#include <hpx/process_local/posix/search_path.hpp>
#include <hpx/process_local/remote_launcher.hpp>

#include <cerrno>
#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <string>
#include <utility>
#include <vector>
#endif

#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hpx::process::posix::initializers {

    // Runs the program on another host: the child runs the launcher instead,
    // which gets the program, its arguments, its environment and its working
    // directory as one command.
    HPX_CXX_CORE_EXPORT class on_host_ : public initializer_base
    {
        // an argument list for execve: the strings, ended by a nullptr
        struct argument_range
        {
            char* const* first;
            char* const* last;

            explicit argument_range(char* const* args) noexcept
              : first(args)
              , last(args)
            {
                while (last != nullptr && *last != nullptr)
                    ++last;
            }

            char* const* begin() const noexcept
            {
                return first;
            }
            char* const* end() const noexcept
            {
                return last;
            }
        };

        // the launcher's command line, with room for the command
        struct launcher_arguments
        {
            std::vector<std::string> strings;
            std::vector<char*> pointers;

            void assign(std::vector<std::string>&& args)
            {
                strings = HPX_MOVE(args);
                pointers.resize(strings.size() + 2);
                std::transform(strings.begin(), strings.end(), pointers.begin(),
                    [](std::string& s) { return s.data(); });
            }

            char** with_command(char* command) noexcept
            {
                pointers[strings.size()] = command;
                return pointers.data();
            }
        };

        static bool is_same_file(
            struct stat const& lhs, struct stat const& rhs) noexcept
        {
            return lhs.st_dev == rhs.st_dev && lhs.st_ino == rhs.st_ino;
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

        // before the child is started: everything that needs memory
        template <class PosixExecutor>
        void on_fork_setup(PosixExecutor& e) const
        {
            e.remote = true;

            with_input_.assign(launcher_.command_line(host_, true));
            without_input_.assign(launcher_.command_line(host_, false));

            candidates_ = search_path_candidates(with_input_.strings.front());
            candidate_pointers_.resize(candidates_.size() + 1);
            std::transform(candidates_.begin(), candidates_.end(),
                candidate_pointers_.begin(),
                [](std::string const& s) { return s.c_str(); });
            candidate_pointers_.back() = nullptr;

#if defined(__FreeBSD__)
            environment_ = freebsd_environ;
#else
            environment_ = environ;
#endif
            has_stdin_ = ::fstat(STDIN_FILENO, &stdin_) == 0;
        }

        // In the child, once all initializers have set up what to run. Only
        // async-signal-safe calls (and mmap, which is a system call): another
        // thread may have held the allocator's lock during the fork.
        template <class PosixExecutor>
        void on_exec_prepare(PosixExecutor& e) const noexcept
        {
            char const* const program =
                e.exe_name != nullptr ? e.exe_name : e.exe;
            if (program == nullptr)
            {
                e.exec_error = EINVAL;
                return;
            }

            // (the first argument is the program's name)
            argument_range args(e.cmd_line);
            if (args.first != args.last)
                ++args.first;

            // the environment of this process (inherit_env) belongs to this
            // machine, it isn't sent
            argument_range const env(e.env == environment_ ? nullptr : e.env);

            std::size_t const size = hpx::process::detail::write_remote_command(
                hpx::process::detail::character_counter(), e.work_dir, env,
                program, args)
                                         .count();
            void* const memory = ::mmap(nullptr, size + 1,
                PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
            if (memory == MAP_FAILED)
            {
                e.exec_error = errno;
                return;
            }
            char* const command = static_cast<char*>(memory);
            *hpx::process::detail::write_remote_command(
                command, e.work_dir, env, program, args) = '\0';

            // The launcher may read the standard input only if it was
            // connected to something for the program. (Initializers defined
            // elsewhere don't tell, they are noticed by the other file.)
            struct stat current = {};
            bool const has_input = ::fstat(STDIN_FILENO, &current) == 0 &&
                (e.binds_stdin ||
                    !(has_stdin_ && is_same_file(current, stdin_)));

            e.exe = candidate_pointers_.front();
            e.exe_candidates = candidate_pointers_.data();
            e.cmd_line = (has_input ? with_input_ : without_input_)
                             .with_command(command);
            e.env = environment_;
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

        // set before the child is started (fork), used in it
        mutable launcher_arguments with_input_;
        mutable launcher_arguments without_input_;
        mutable std::vector<std::string> candidates_;
        mutable std::vector<char const*> candidate_pointers_;
        mutable char** environment_ = nullptr;
        mutable struct stat stdin_ = {};
        mutable bool has_stdin_ = false;
    };

    HPX_CXX_CORE_EXPORT inline on_host_ on_host(
        std::string host, remote_launcher launcher = ssh())
    {
        return on_host_(HPX_MOVE(host), HPX_MOVE(launcher));
    }
}    // namespace hpx::process::posix::initializers

#endif
