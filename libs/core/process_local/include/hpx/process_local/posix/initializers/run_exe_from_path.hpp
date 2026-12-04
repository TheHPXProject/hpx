//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/process_local/posix/initializers/initializer_base.hpp>
#include <hpx/process_local/posix/search_path.hpp>

#include <string>
#include <utility>

namespace hpx::process::posix::initializers {

    // The program, looked for as execvp(3) does (search_path), before the
    // child is started; one that isn't found isn't started (throws).
    HPX_CXX_CORE_EXPORT class run_exe_from_path_ : public initializer_base
    {
    public:
        run_exe_from_path_() = default;

        explicit run_exe_from_path_(std::string name)
          : name_(HPX_MOVE(name))
        {
        }

        template <class PosixExecutor>
        void on_fork_setup(PosixExecutor&) const
        {
            path_ = search_path(name_);
            if (path_.empty())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "process::run_exe_from_path", "the program isn't found: {}",
                    name_);
            }
            cmd_line_[0] = const_cast<char*>(name_.c_str());
            cmd_line_[1] = nullptr;
        }

        template <class PosixExecutor>
        void on_exec_setup(PosixExecutor& e) const
        {
            e.exe = path_.c_str();
            if (!e.cmd_line)
                e.cmd_line = cmd_line_;
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & name_;
        }

        std::string name_;
        // set before the child is started (fork), read in it
        mutable std::string path_;
        mutable char* cmd_line_[2] = {nullptr, nullptr};
    };

    HPX_CXX_CORE_EXPORT inline run_exe_from_path_ run_exe_from_path(
        std::string name)
    {
        return run_exe_from_path_(HPX_MOVE(name));
    }
}    // namespace hpx::process::posix::initializers

#endif
