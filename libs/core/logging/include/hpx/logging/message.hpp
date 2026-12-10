// message.hpp

// Boost Logging library
//
// Author: John Torjo, www.torjo.com
//
// Copyright (C) 2007 John Torjo (see www.torjo.com for email)
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)
//
// See http://www.boost.org for updates, documentation, and revision history.
// See http://www.torjo.com/log2/ for more details

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <ios>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#endif

namespace hpx::util::logging {

    /**
        @brief Optimizes the formatting for pre-pending and/or appending
        strings to the original message

        It keeps all the modified message in one string.
        Useful if some formatter needs to access the whole
        string at once.

        reserve() - the size that is reserved for pre-pending
        (similar to string::reserve function)

        Note : as strings are prepended, reserve() shrinks.
    */
    HPX_CXX_CORE_EXPORT class message
    {
    public:
        message() = default;

        /**
            @param msg - the message that is originally cached
         */
        explicit message([[maybe_unused]] std::stringstream msg) noexcept
          : m_full_msg_computed(false)
#if defined(HPX_COMPUTE_HOST_CODE)
          , m_str(HPX_MOVE(msg))
#endif
        {
        }

        message(message&& other) noexcept
          : m_full_msg_computed(other.m_full_msg_computed)
#if defined(HPX_COMPUTE_HOST_CODE)
          , m_full_msg(HPX_MOVE(other.m_full_msg))
#endif
#if defined(HPX_COMPUTE_HOST_CODE)
          , m_str(HPX_MOVE(other.m_str))
#endif
        {
            other.m_full_msg_computed = false;
        }

        message& operator=(message&& other) noexcept
        {
            m_full_msg_computed = other.m_full_msg_computed;
            other.m_full_msg_computed = false;
#if defined(HPX_COMPUTE_HOST_CODE)
            m_full_msg = HPX_MOVE(other.m_full_msg);
#endif
#if defined(HPX_COMPUTE_HOST_CODE)
            m_str = HPX_MOVE(other.m_str);
#endif
            return *this;
        }

        // Adding to a message never throws: a log statement must not make
        // the operation it reports fail, often after that operation has
        // already changed some state (a scheduler logs a new thread after
        // it was queued). If formatting fails (out of memory, a bad format
        // string), the rest of the text is dropped.
        template <typename T>
        message& operator<<(T&& v) noexcept
        {
            try
            {
                m_str << HPX_FORWARD(T, v);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (...)
            {
            }
            m_full_msg_computed = false;
            return *this;
        }

        template <typename... Args>
        message& format(
            std::string_view format_str, Args const&... args) noexcept
        {
            try
            {
                util::format_to(m_str, format_str, args...);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (...)
            {
            }
            m_full_msg_computed = false;
            return *this;
        }

        /**
            returns the full string
        */
        std::string const& full_string() const
        {
            if (!m_full_msg_computed)
            {
                m_full_msg_computed = true;
                m_full_msg = m_str.str();
            }
            return m_full_msg;
        }

        // Whether no text was added, without copying the text (which could
        // fail): the put position of the stream is the length of the text
        // written to it.
        bool empty() const noexcept
        {
            if (m_full_msg_computed)
            {
                return m_full_msg.empty();
            }
            return static_cast<std::streamoff>(m_str.rdbuf()->pubseekoff(
                       0, std::ios_base::cur, std::ios_base::out)) <= 0;
        }

        friend std::ostream& operator<<(std::ostream& os, message const& value)
        {
            return os << value.m_str.rdbuf();
        }

    private:
        // caching
        mutable bool m_full_msg_computed = false;
        mutable std::string m_full_msg;

        std::stringstream m_str;
    };
}    // namespace hpx::util::logging
