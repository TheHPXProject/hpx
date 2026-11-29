//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/tuning/ini_file.hpp>
#include <hpx/tuning/tuned_setting.hpp>

#include <cstddef>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace hpx::tuning {

    namespace {

        // the key as written in its section (see to_ini): HPX's ini reader
        // takes a key without a dot as one of its section and a key with
        // dots from the root, so a key of the section is written as its name
        // if that has no dot, and every other key in full
        std::string_view key_in_section(
            std::string_view const key, std::string_view const section) noexcept
        {
            if (key.size() > section.size() &&
                key.substr(0, section.size()) == section &&
                key[section.size()] == '.')
            {
                std::string_view const name = key.substr(section.size() + 1);
                if (name.find('.') == std::string_view::npos)
                    return name;
            }
            return key;
        }

        // A comment as lines of at most max_comment_line characters: "# "
        // and the text, broken at blanks, the following lines indented
        // ("#   "); a word longer than a line is broken where the line ends.
        // HPX's ini reader cuts comments off with an expression that
        // recurses once per character, which overflows an HPX thread's stack
        // on lines of a few hundred characters.
        void write_comment_line(std::ostringstream& os, std::string_view text)
        {
            std::string_view prefix = "# ";
            while (true)
            {
                std::size_t const room = max_comment_line - prefix.size();
                if (text.size() <= room)
                {
                    os << prefix << text << "\n";
                    return;
                }
                std::size_t end = text.rfind(' ', room);
                if (end == std::string_view::npos || end == 0)
                    end = room;
                os << prefix << text.substr(0, end) << "\n";
                text.remove_prefix(end);
                while (!text.empty() && text.front() == ' ')
                    text.remove_prefix(1);
                if (text.empty())
                    return;
                prefix = "#   ";
            }
        }

        // A text with line breaks as one comment per line, so that every
        // line written starts with '#'.
        void write_comment(std::ostringstream& os, std::string_view text)
        {
            while (true)
            {
                std::size_t const end = text.find_first_of("\r\n");
                write_comment_line(os, text.substr(0, end));
                if (end == std::string_view::npos)
                    return;
                // "\r\n" is one line break
                bool const crlf = text[end] == '\r' && end + 1 != text.size() &&
                    text[end + 1] == '\n';
                text.remove_prefix(end + (crlf ? 2 : 1));
                if (text.empty())
                    return;
            }
        }
    }    // namespace

    std::string to_ini(std::vector<ini_section> const& sections,
        std::vector<std::string> const& comments, int const year)
    {
        // the header of the written file, not of this one
        // REUSE-IgnoreStart
        std::ostringstream os;
        os << "# Copyright (c) " << year << " TheHPXProject\n"
           << "#\n"
           << "# SPDX-License-Identifier: BSL-1.0\n"
           << "# Distributed under the Boost Software License, Version 1.0. "
              "(See accompanying\n"
           << "# file LICENSE_1_0.txt or copy at "
              "http://www.boost.org/LICENSE_1_0.txt)\n";
        // REUSE-IgnoreEnd
        if (!comments.empty())
            os << "#\n";
        for (std::string const& c : comments)
            write_comment(os, c);

        // the version of the file, before what it holds
        os << "\n[hpx.tuning]\n";
        write_comment(os, "the version of this file's format");
        os << "file_version = " << file_version << "\n";

        for (ini_section const& section : sections)
        {
            os << "\n[" << section.name << "]\n";
            if (!section.comment.empty())
                write_comment(os, section.comment);
            for (tuned_setting const& s : section.settings)
            {
                // a setting without a reason has no comment
                if (s.is_default)
                    write_comment(os, s.reason + " (HPX's default)");
                else if (!s.reason.empty())
                    write_comment(os, s.reason);
                os << key_in_section(s.key, section.name) << " = " << s.value
                   << "\n";
            }
        }
        return os.str();
    }
}    // namespace hpx::tuning
