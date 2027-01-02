//  Copyright (c) 2020 ETH Zurich
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cctype>
#include <cwctype>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <string>
#include <type_traits>
#endif

namespace hpx::string_util {

    namespace detail {

        HPX_CXX_CORE_EXPORT template <typename Char, typename Traits,
            typename Allocator>
        struct is_any_of_pred
        {
            using string_type = std::basic_string<Char, Traits, Allocator>;

            bool operator()(Char c) const noexcept
            {
                return chars.find(c) != string_type::npos;
            }

            string_type chars;
        };
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename Char, typename Traits,
        typename Allocator>
    detail::is_any_of_pred<Char, Traits, Allocator> is_any_of(
        std::basic_string<Char, Traits, Allocator> const& chars)
    {
        return detail::is_any_of_pred<Char, Traits, Allocator>{chars};
    }

    HPX_CXX_CORE_EXPORT template <typename Char, typename Traits,
        typename Allocator>
    detail::is_any_of_pred<Char, Traits, Allocator> is_any_of(
        std::basic_string<Char, Traits, Allocator>&& chars)
    {
        return detail::is_any_of_pred<Char, Traits, Allocator>{HPX_MOVE(chars)};
    }

    HPX_CXX_CORE_EXPORT template <typename Char>
    auto is_any_of(Char const* chars)
    {
        return detail::is_any_of_pred<Char, std::char_traits<Char>,
            std::allocator<Char>>{std::basic_string<Char>{chars}};
    }

    HPX_CXX_CORE_EXPORT struct is_space
    {
        template <typename Char>
        bool operator()(Char c) const noexcept
        {
            if constexpr (sizeof(Char) == 1)
            {
                return std::isspace(static_cast<unsigned char>(c)) != 0;
            }
            else
            {
                using unsigned_char_t = std::make_unsigned_t<Char>;
                return std::iswspace(static_cast<std::wint_t>(
                           static_cast<unsigned_char_t>(c))) != 0;
            }
        }
    };
}    // namespace hpx::string_util
