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
#include <algorithm>
#include <iterator>
#include <string>
#include <type_traits>
#endif

namespace hpx::string_util {

    HPX_CXX_CORE_EXPORT template <typename CharT, class Traits, class Alloc>
    void to_lower(std::basic_string<CharT, Traits, Alloc>& s)
    {
        std::transform(
            std::begin(s), std::end(s), std::begin(s), [](CharT c) noexcept {
                if constexpr (sizeof(CharT) == 1)
                {
                    return static_cast<CharT>(
                        std::tolower(static_cast<unsigned char>(c)));
                }
                else
                {
                    using unsigned_char_t = std::make_unsigned_t<CharT>;
                    return static_cast<CharT>(
                        std::towlower(static_cast<std::wint_t>(
                            static_cast<unsigned_char_t>(c))));
                }
            });
    }
}    // namespace hpx::string_util
