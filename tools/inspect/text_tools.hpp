//  Copyright (c) 2027 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace boost { namespace inspect {

    // Split a text at each separator and keep the empty parts. An empty text
    // has no parts.
    inline std::vector<std::string> split(
        std::string const& text, char const separator)
    {
        std::vector<std::string> parts;
        if (text.empty())
        {
            return parts;
        }

        std::size_t begin = 0;
        std::size_t end = text.find(separator);
        while (end != std::string::npos)
        {
            parts.push_back(text.substr(begin, end - begin));
            begin = end + 1;
            end = text.find(separator, begin);
        }
        parts.push_back(text.substr(begin));
        return parts;
    }

    // Split a text into its lines, without the line ends ("\n", "\r\n", or
    // "\r").
    inline std::vector<std::string> split_lines(std::string const& text)
    {
        std::vector<std::string> lines;
        for (std::string& line : split(text, '\n'))
        {
            std::size_t const first_cr = line.find('\r');
            if (first_cr == std::string::npos)
            {
                lines.push_back(std::move(line));
            }
            else if (first_cr == line.size() - 1)
            {
                line.pop_back();
                lines.push_back(std::move(line));
            }
            else
            {
                for (std::string& part : split(line, '\r'))
                {
                    lines.push_back(std::move(part));
                }
            }
        }
        return lines;
    }

    inline void to_lower(std::string& text)
    {
        std::transform(text.begin(), text.end(), text.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }

    // Encode a file name for the html report. This encodes the colon as well:
    // a colon that isn't encoded ends the file name in the list of problems.
    inline std::string html_encode(std::string const& text)
    {
        std::string encoded;
        for (char const c : text)
        {
            switch (c)
            {
            case '&':
                encoded += "&amp;";
                break;
            case '<':
                encoded += "&lt;";
                break;
            case '>':
                encoded += "&gt;";
                break;
            case '"':
                encoded += "&quot;";
                break;
            case ':':
                encoded += "&#58;";
                break;
            default:
                encoded += c;
                break;
            }
        }
        return encoded;
    }
}}    // namespace boost::inspect
