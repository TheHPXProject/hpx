//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/string_util/shell_quote.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#endif

namespace hpx::string_util {

    /// Writes an argument such that a POSIX shell reads it back unchanged:
    /// in single quotes, with each single quote in it replaced by '\''.
    ///
    /// It doesn't allocate memory if the iterator doesn't, so it can be used
    /// in a child process after fork.
    ///
    /// \param arg  The argument.
    /// \param dest Where the quoted argument is written to.
    ///
    /// \returns    The iterator behind the last character written.
    HPX_CXX_CORE_EXPORT template <typename OutputIterator>
    OutputIterator shell_quote(std::string_view arg, OutputIterator dest)
    {
        constexpr std::string_view escaped_quote = R"('\'')";

        *dest++ = '\'';
        std::for_each(arg.begin(), arg.end(), [&](char const c) {
            if (c == '\'')
                dest =
                    std::copy(escaped_quote.begin(), escaped_quote.end(), dest);
            else
                *dest++ = c;
        });
        *dest++ = '\'';
        return dest;
    }

    /// Returns an argument such that a POSIX shell reads it back unchanged.
    ///
    /// \param arg  The argument.
    ///
    /// \returns    The quoted argument.
    HPX_CXX_CORE_EXPORT inline std::string shell_quote(std::string_view arg)
    {
        std::string result;
        shell_quote(arg, std::back_inserter(result));
        return result;
    }
}    // namespace hpx::string_util
