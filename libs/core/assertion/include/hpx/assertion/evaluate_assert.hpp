//  Copyright (c) 2019 Thomas Heller
//  Copyright (c) 2022-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/assertion/source_location.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <cstddef>
#include <string>
#include <type_traits>
#endif

namespace hpx::assertion::detail {

    /// \cond NOINTERNAL
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void handle_assert(
        hpx::source_location const& loc, char const* expr,
        std::string const& msg) noexcept;

    HPX_CXX_CORE_EXPORT template <typename T>
    inline decltype(auto) format_assert_operand(T const& value)
    {
        using value_type = std::remove_cv_t<T>;
        if constexpr (std::is_same_v<value_type, std::nullptr_t>)
        {
            return static_cast<char const*>("(null)");
        }
        else if constexpr (std::is_same_v<value_type, char*> ||
            std::is_same_v<value_type, char const*>)
        {
            return value ? value : static_cast<char const*>("(null)");
        }
        else if constexpr (std::is_volatile_v<T> && std::is_scalar_v<T>)
        {
            return value_type(value);
        }
        else
        {
            return (value);
        }
    }
    /// \endcond
}    // namespace hpx::assertion::detail
