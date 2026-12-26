//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/process_local/remote_launcher.hpp
/// \page hpx::process::remote_launcher, hpx::process::ssh, hpx::process::srun
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/serialization.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::process {

    /// The arguments of a launcher, given one by one or as a single string,
    /// which is split into them as HPX does it for its command line options
    /// (with quotes and backslashes). Give arguments that are empty or contain
    /// quotes one by one.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT launcher_options
    {
    public:
        launcher_options() = default;

        /// \param options The arguments in one string, for instance
        ///                "-p 2222".
        launcher_options(char const* options);
        launcher_options(std::string const& options);

        /// \param options The arguments, for instance {"-p", "2222"}.
        launcher_options(std::initializer_list<std::string> options);
        launcher_options(std::vector<std::string> options);

        /// Returns the arguments.
        std::vector<std::string> const& get() const noexcept
        {
            return options_;
        }

    private:
        std::vector<std::string> options_;
    };

    /// A program on this machine that runs a command on another one, for
    /// instance ssh (see \a hpx::process::on_host).
    ///
    /// It gets the command, for a POSIX shell, as its last argument. Its exit
    /// code has to be the one of the command, and its standard streams those
    /// of the command.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT remote_launcher
    {
    public:
        remote_launcher() = default;

        /// \param command  The launcher and its arguments. Each {host} in the
        ///                 arguments is replaced by the name of the host,
        ///                 which is added at the end if there is none.
        /// \param no_input The arguments added behind the launcher's name if
        ///                 the command gets no standard input of its own, so
        ///                 that the launcher doesn't read the one of this
        ///                 process.
        explicit remote_launcher(std::vector<std::string> command,
            std::vector<std::string> no_input = {});

        /// Returns the launcher's command line, without the command to run.
        ///
        /// \param host      The name of the host.
        /// \param has_input Whether the command has a standard input.
        std::vector<std::string> command_line(
            std::string const& host, bool has_input) const;

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // clang-format off
            ar & command_ & no_input_;
            // clang-format on
        }

        std::vector<std::string> command_;
        std::vector<std::string> no_input_;
    };

    /// Launches with any other program.
    ///
    /// \param command The launcher and its arguments, for instance
    ///                "my_launcher --node {host}" (see
    ///                \a hpx::process::remote_launcher).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT remote_launcher launcher_command(
        launcher_options const& command);

    /// Launches with ssh. It never asks for a password, so the host has to
    /// accept a key, and it gives up if the host doesn't answer anymore.
    ///
    /// Ending ssh, for instance with \a hpx::process::terminate, usually
    /// doesn't end the program on the other host.
    ///
    /// \param options Further options, for instance "-p 2222" or
    ///                {"-p", "2222"}. They are used instead of the ones set
    ///                here.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT remote_launcher ssh(
        launcher_options const& options = {});

    /// Launches with Slurm's srun, as one task on a host that belongs to the
    /// allocation of this process. The new job step shares the resources with
    /// the running ones (--overlap).
    ///
    /// Unlike ssh, srun gives the program the environment of this process as
    /// well, unless told otherwise (for instance with "--export=NONE").
    ///
    /// \param options Further options, for instance "--cpus-per-task=8".
    ///                They are used instead of the ones set here.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT remote_launcher srun(
        launcher_options const& options = {});
}    // namespace hpx::process

#include <hpx/config/warnings_suffix.hpp>
