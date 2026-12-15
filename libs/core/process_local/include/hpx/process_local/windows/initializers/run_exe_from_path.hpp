//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/modules/serialization.hpp>

#include <hpx/process_local/windows/initializers/initializer_base.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <utility>
#endif

namespace hpx::process::windows::initializers {

    // The program is left to CreateProcess, as it reads the first word of
    // the command line (set_args, set_cmd_line, or the name alone): a name
    // with a directory is that file (with .exe appended if it has no
    // extension), a bare name is looked for in CreateProcess's order (the
    // application's directory, the current one, the system directories,
    // then the PATH). It does neither for an application name, which
    // run_exe and set_args give, so the executor passes none.
    HPX_CXX_CORE_EXPORT class run_exe_from_path_ : public initializer_base
    {
    public:
        run_exe_from_path_() = default;

        explicit run_exe_from_path_(std::string name)
          : name_(HPX_MOVE(name))
        {
        }

        template <typename WindowsExecutor>
        void on_CreateProcess_setup(WindowsExecutor& e) const
        {
            e.search_exe = true;
            if (!e.cmd_line)
            {
                // in quotes if it has a blank, where CreateProcess would
                // end the program's name otherwise
                bool const blank =
                    name_.find_first_of(" \t") != std::string::npos;
                cmd_line_ = blank ? '"' + name_ + '"' : name_;
                e.cmd_line = cmd_line_.data();
            }
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & name_;
        }

        std::string name_;
        // the command line if nothing else gives one (CreateProcess may
        // write to it)
        mutable std::string cmd_line_;
    };

    HPX_CXX_CORE_EXPORT inline run_exe_from_path_ run_exe_from_path(
        std::string name)
    {
        return run_exe_from_path_(HPX_MOVE(name));
    }
}    // namespace hpx::process::windows::initializers

#endif
