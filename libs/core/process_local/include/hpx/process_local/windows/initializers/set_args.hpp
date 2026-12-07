// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/modules/serialization.hpp>

#include <hpx/process_local/windows/initializers/initializer_base.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#endif
#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <sstream>
#include <string>
#include <utility>
#endif

namespace hpx::process::windows::initializers {

    HPX_CXX_CORE_EXPORT template <typename Range>
    class set_args_ : public initializer_base
    {
    private:
        using ConstIterator = Range::const_iterator;
        using String = Range::value_type;
        using Char = String::value_type;
        using OStringStream = std::basic_ostringstream<Char>;

    public:
        set_args_() = default;

        explicit set_args_(Range const& args)
        {
            ConstIterator it = std::begin(args);
            ConstIterator end = std::end(args);
            if (it != end)
            {
                exe_ = *it;
                OStringStream os;
                append_program_name(os, *it);
                for (++it; it != end; ++it)
                {
                    os << static_cast<Char>(' ');
                    append_quoted(os, *it);
                }
                cmd_line_ = os.str();
            }
            else
            {
                exe_.clear();
                cmd_line_.clear();
            }
        }

        template <typename WindowsExecutor>
        void on_CreateProcess_setup(WindowsExecutor& e) const noexcept
        {
            e.cmd_line = const_cast<char*>(cmd_line_.c_str());
            if (!e.exe && !exe_.empty())
                e.exe = exe_.c_str();
        }

    private:
        // The program's name, the first argument, as the C runtime reads it
        // back: up to the next blank, or between quotes as it is (without
        // escapes, a file name has no quotes), so in quotes only if it is
        // empty or has a blank.
        static void append_program_name(OStringStream& os, String const& name)
        {
            constexpr Char quote = static_cast<Char>('"');
            bool const needs_quotes = name.empty() ||
                std::any_of(name.begin(), name.end(), [](Char c) {
                    return c == static_cast<Char>(' ') ||
                        c == static_cast<Char>('\t');
                });
            if (needs_quotes)
                os << quote << name << quote;
            else
                os << name;
        }

        // One later argument as the C runtime reads it back from the command line
        // (CommandLineToArgvW's rules): in quotes if it is empty or has a
        // blank or a quote, a quote escaped with a backslash, and the
        // backslashes in front of a quote or of the closing quote doubled.
        static void append_quoted(OStringStream& os, String const& arg)
        {
            constexpr Char quote = static_cast<Char>('"');
            constexpr Char backslash = static_cast<Char>('\\');

            bool const needs_quotes =
                arg.empty() || std::any_of(arg.begin(), arg.end(), [](Char c) {
                    return c == static_cast<Char>(' ') ||
                        c == static_cast<Char>('\t') ||
                        c == static_cast<Char>('\n') ||
                        c == static_cast<Char>('\v') || c == quote;
                });
            if (!needs_quotes)
            {
                os << arg;
                return;
            }

            os << quote;
            std::size_t backslashes = 0;
            for (Char const c : arg)
            {
                if (c == backslash)
                {
                    ++backslashes;
                    continue;
                }
                std::size_t const n =
                    c == quote ? 2 * backslashes + 1 : backslashes;
                for (std::size_t i = 0; i != n; ++i)
                    os << backslash;
                backslashes = 0;
                os << c;
            }
            for (std::size_t i = 0; i != 2 * backslashes; ++i)
                os << backslash;
            os << quote;
        }

        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // clang-format off
                ar & exe_ & cmd_line_;
            // clang-format on
        }

        String exe_;
        String cmd_line_;
    };

    HPX_CXX_CORE_EXPORT template <typename Range>
    auto set_args(Range const& range)
    {
        return set_args_<Range>(range);
    }
}    // namespace hpx::process::windows::initializers

#endif
