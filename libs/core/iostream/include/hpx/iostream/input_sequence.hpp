//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// (C) Copyright 2008 CodeRage, LLC (turkanis at coderage dot com)
// (C) Copyright 2003-2007 Jonathan Turkanis

// See http://www.boost.org/libs/iostreams for documentation.

#pragma once

#include <hpx/config.hpp>
#include <hpx/iostream/operations_fwd.hpp>
#include <hpx/iostream/traits.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::iostream {

    namespace detail {

        HPX_CXX_CORE_EXPORT template <typename T>
        struct input_sequence_impl;
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename T>
    decltype(auto) input_sequence(T&& t)
    {
        return detail::input_sequence_impl<T>::input_sequence(
            HPX_FORWARD(T, t));
    }

    namespace detail {

        //------------------Definition of direct_impl-------------------------------//
        HPX_CXX_CORE_EXPORT template <typename T>
        struct input_sequence_impl
          : std::conditional_t<detail::is_custom_v<T>, operations<T>,
                input_sequence_impl<direct_tag>>
        {
        };

        template <>
        struct input_sequence_impl<direct_tag>
        {
            template <typename U>
            static decltype(auto) input_sequence(U&& u)
            {
                return u.input_sequence();
            }
        };
    }    // namespace detail
}    // namespace hpx::iostream

#include <hpx/config/warnings_suffix.hpp>
