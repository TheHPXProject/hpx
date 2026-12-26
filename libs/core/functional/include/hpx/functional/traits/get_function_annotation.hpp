//  Copyright (c) 2017-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/tracing.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <type_traits>
#endif

namespace hpx::traits {

    // The default get_function_annotation derives from this: a function of
    // such a type never has a name.
    HPX_CXX_CORE_EXPORT struct no_function_annotation
    {
    };

    // By default, we don't know anything about the function's name
    HPX_CXX_CORE_EXPORT template <typename F, typename Enable = void>
    struct get_function_annotation : no_function_annotation
    {
        static constexpr char const* call(F const& /*f*/) noexcept
        {
            return nullptr;
        }
    };

    // Whether a function of type F can have a name: false if the default
    // get_function_annotation is used for it.
    HPX_CXX_CORE_EXPORT template <typename F>
    inline constexpr bool has_function_annotation_v =
        !std::is_base_of_v<no_function_annotation, get_function_annotation<F>>;

    HPX_CXX_CORE_EXPORT template <typename F, typename Enable = void>
    struct get_function_annotation_tracing
    {
        static hpx::tracing::annotation_handle call(F const& f)
        {
            static hpx::tracing::annotation_handle sh =
                hpx::tracing::create_annotation_handle(
                    get_function_annotation<F>::call(f));
            return sh;
        }
    };

    // A wrapper of a function (see wrapped_function_traits) has the
    // annotation of the function it wraps.
    template <typename F>
    struct get_function_annotation<F, std::enable_if_t<wrapping_function<F>>>
    {
        static constexpr char const* call(F const& f) noexcept
        {
            return get_function_annotation<wrapped_function_t<F>>::call(
                unwrap_function(f));
        }
    };

    template <typename F>
    struct get_function_annotation_tracing<F,
        std::enable_if_t<wrapping_function<F>>>
    {
        static hpx::tracing::annotation_handle call(F const& f)
        {
            return get_function_annotation_tracing<wrapped_function_t<F>>::call(
                unwrap_function(f));
        }
    };
}    // namespace hpx::traits
