//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/string_util.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <string_view>
#endif

namespace hpx::process::detail {

    // an output iterator that counts the characters written to it
    HPX_CXX_CORE_EXPORT class character_counter
    {
    public:
        using iterator_category = std::output_iterator_tag;
        using value_type = void;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = void;

        character_counter& operator*() noexcept
        {
            return *this;
        }
        character_counter& operator++() noexcept
        {
            return *this;
        }
        character_counter& operator++(int) noexcept
        {
            return *this;
        }
        character_counter& operator=(char) noexcept
        {
            ++count_;
            return *this;
        }

        std::size_t count() const noexcept
        {
            return count_;
        }

    private:
        std::size_t count_ = 0;
    };

    // Writes the command that runs a program on another host, for a POSIX
    // shell: it changes to the directory (if not null), adds the variables
    // (name=value) to the environment there, and runs the program. The
    // strings of the ranges convert to std::string_view.
    //
    // The program is called between fork and exec: this doesn't allocate
    // memory if the iterator doesn't.
    HPX_CXX_CORE_EXPORT template <typename OutputIterator, typename Env,
        typename Args>
    OutputIterator write_remote_command(OutputIterator dest,
        char const* directory, Env const& env, std::string_view program,
        Args const& args)
    {
        auto const write = [&](std::string_view s) {
            dest = std::copy(s.begin(), s.end(), dest);
        };
        auto const write_quoted = [&](std::string_view s) {
            *dest++ = ' ';
            dest = hpx::string_util::shell_quote(s, dest);
        };
        // (env would run anything else as the program)
        auto const is_variable = [](std::string_view s) {
            return s.find('=') != std::string_view::npos;
        };

        if (directory != nullptr)
        {
            write("cd --");
            write_quoted(directory);
            write(" && ");
        }

        // (a program whose name starts with a - isn't an option; not all
        // shells know the -- otherwise)
        bool const is_option = program.starts_with('-');
        write("exec");
        if (std::any_of(env.begin(), env.end(), is_variable))
        {
            write(" env --");
            std::for_each(env.begin(), env.end(), [&](std::string_view s) {
                if (is_variable(s))
                    write_quoted(s);
            });
            // (env would read a program with a = in its name as a variable)
            write(is_option ? R"( /bin/sh -c 'exec -- "$@"' sh)" :
                              R"( /bin/sh -c 'exec "$@"' sh)");
        }
        else if (is_option)
        {
            write(" --");
        }
        write_quoted(program);
        std::for_each(args.begin(), args.end(), write_quoted);
        return dest;
    }
}    // namespace hpx::process::detail
