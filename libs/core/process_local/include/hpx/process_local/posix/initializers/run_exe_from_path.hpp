//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/serialization.hpp>

#include <hpx/process_local/posix/initializers/initializer_base.hpp>
#include <hpx/process_local/posix/search_path.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <utility>
#include <vector>
#endif

namespace hpx::process::posix::initializers {

    // The program, looked for as execvp(3) does: the child tries the paths
    // of search_path_candidates in their order, going on after one that
    // isn't there or can't be run (see the executor), so that a relative
    // entry of the search path is relative to the child's working
    // directory, as with execvp. One that isn't found isn't started (the
    // launch fails).
    HPX_CXX_CORE_EXPORT class run_exe_from_path_ : public initializer_base
    {
    public:
        run_exe_from_path_() = default;

        explicit run_exe_from_path_(std::string name)
          : name_(HPX_MOVE(name))
        {
        }

        // before the child is started: the candidates are put together
        // here, as the child may only make async-signal-safe calls
        template <class PosixExecutor>
        void on_fork_setup(PosixExecutor&) const
        {
            candidates_ = search_path_candidates(name_);
            pointers_.clear();
            for (std::string const& candidate : candidates_)
                pointers_.push_back(candidate.c_str());
            pointers_.push_back(nullptr);

            cmd_line_[0] = const_cast<char*>(name_.c_str());
            cmd_line_[1] = nullptr;
        }

        template <class PosixExecutor>
        void on_exec_setup(PosixExecutor& e) const
        {
            e.exe = pointers_.front();
            e.exe_candidates = pointers_.data();
            e.exe_name = name_.c_str();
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
        mutable std::vector<std::string> candidates_;
        mutable std::vector<char const*> pointers_;
        mutable char* cmd_line_[2] = {nullptr, nullptr};
    };

    HPX_CXX_CORE_EXPORT inline run_exe_from_path_ run_exe_from_path(
        std::string name)
    {
        return run_exe_from_path_(HPX_MOVE(name));
    }
}    // namespace hpx::process::posix::initializers

#endif
