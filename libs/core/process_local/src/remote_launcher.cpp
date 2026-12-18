//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/process_local/remote_launcher.hpp>

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hpx::process {

    namespace {

        constexpr std::string_view host_placeholder = "{host}";

        // replaces each {host}, returns whether there was one
        bool replace_host(std::string& arg, std::string const& host)
        {
            std::size_t pos = arg.find(host_placeholder);
            bool const found = pos != std::string::npos;
            while (pos != std::string::npos)
            {
                arg.replace(pos, host_placeholder.size(), host);
                pos = arg.find(host_placeholder, pos + host.size());
            }
            return found;
        }

        std::vector<std::string> split_options(std::string const& options)
        {
#if defined(HPX_WINDOWS)
            return hpx::program_options::split_winmain(options);
#else
            return hpx::program_options::split_unix(options);
#endif
        }
    }    // namespace

    launcher_options::launcher_options(char const* options)
      : options_(split_options(options))
    {
    }

    launcher_options::launcher_options(std::string const& options)
      : options_(split_options(options))
    {
    }

    launcher_options::launcher_options(
        std::initializer_list<std::string> options)
      : options_(options)
    {
    }

    launcher_options::launcher_options(std::vector<std::string> options)
      : options_(HPX_MOVE(options))
    {
    }

    remote_launcher::remote_launcher(
        std::vector<std::string> command, std::vector<std::string> no_input)
      : command_(HPX_MOVE(command))
      , no_input_(HPX_MOVE(no_input))
    {
        if (command_.empty() || command_.front().empty())
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::process::remote_launcher", "the launcher has no name");
        }
    }

    std::vector<std::string> remote_launcher::command_line(
        std::string const& host, bool has_input) const
    {
        // a name that starts with a dash would be read as an option
        if (host.empty() || host.front() == '-')
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::process::remote_launcher::command_line",
                "'{}' isn't the name of a host", host);
        }
        if (command_.empty())
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::process::remote_launcher::command_line",
                "the launcher has no name");
        }

        std::vector<std::string> result = command_;
        auto const replaced = std::count_if(result.begin() + 1, result.end(),
            [&](std::string& arg) { return replace_host(arg, host); });
        if (replaced == 0)
            result.push_back(host);

        if (!has_input)
        {
            result.insert(
                result.begin() + 1, no_input_.begin(), no_input_.end());
        }
        return result;
    }

    remote_launcher launcher_command(launcher_options const& command)
    {
        return remote_launcher(command.get());
    }

    remote_launcher ssh(launcher_options const& options)
    {
        // (ssh uses the first value it gets for an option)
        std::vector<std::string> command = {"ssh"};
        command.insert(
            command.end(), options.get().begin(), options.get().end());
        command.insert(command.end(),
            {"-T", "-oBatchMode=yes", "-oServerAliveInterval=30", "--",
                std::string(host_placeholder)});
        return remote_launcher(HPX_MOVE(command), {"-n"});
    }

    remote_launcher srun(launcher_options const& options)
    {
        // (srun uses the last value it gets for an option)
        std::vector<std::string> command = {
            "srun", "--nodes=1", "--ntasks=1", "--overlap"};
        command.insert(
            command.end(), options.get().begin(), options.get().end());
        command.insert(command.end(),
            {"--nodelist=" + std::string(host_placeholder), "/bin/sh", "-c"});
        return remote_launcher(HPX_MOVE(command), {"--input=none"});
    }
}    // namespace hpx::process
