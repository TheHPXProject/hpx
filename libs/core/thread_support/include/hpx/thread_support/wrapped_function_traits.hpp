//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file wrapped_function_traits.hpp
/// Function objects that call another function object unchanged.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <type_traits>
#endif

namespace hpx::traits {

    /// Tells HPX that the function objects of the type \a F wrap another
    /// function object and call it with their arguments unchanged, as the
    /// wrappers other libraries put around the functions users give them do.
    /// What HPX knows about the wrapped function (its task size and stack
    /// size, the operation it performs, see is_typed_builtin_operation and
    /// comparator_order) then holds for the wrapper too.
    ///
    /// A wrapper type declares this with the members
    ///
    ///     using wrapped_function_type = <the type of the wrapped function>;
    ///     wrapped_function_type const& wrapped_function() const noexcept;
    ///
    /// where wrapped_function returns the wrapped function object, as a
    /// transparent comparator declares is_transparent. A wrapper type that
    /// can't be changed is declared by specializing wrapped_function_traits
    /// with the members
    ///
    ///     using type = <the type of the wrapped function object>;
    ///     static type const& unwrap(F const& f) noexcept;
    ///
    /// where unwrap returns the wrapped function object of \a f. A
    /// specialization wins over the members.
    HPX_CXX_CORE_EXPORT template <typename F, typename Enable = void>
    struct wrapped_function_traits
    {
    };

    namespace detail {

        // A wrapper that declares the function it wraps with its members (a
        // qualified type is not a wrapper, see wrapping_function).
        template <typename F>
        concept wrapper_with_members =
            std::is_same_v<F, std::remove_cvref_t<F>> && requires(F const& f) {
                typename F::wrapped_function_type;
                {
                    f.wrapped_function()
                } -> std::same_as<typename F::wrapped_function_type const&>;
            };
    }    // namespace detail

    template <typename F>
        requires(detail::wrapper_with_members<F>)
    struct wrapped_function_traits<F>
    {
        using type = F::wrapped_function_type;

        [[nodiscard]] static constexpr type const& unwrap(F const& f) noexcept
        {
            return f.wrapped_function();
        }
    };

    /// Whether \a F is a wrapper of another function object (see
    /// wrapped_function_traits). A qualified type is not, the traits that
    /// forward to the wrapped function remove the qualifiers first.
    HPX_CXX_CORE_EXPORT template <typename F>
    concept wrapping_function =
        requires { typename wrapped_function_traits<F>::type; };

    /// The type of the function object the wrapper \a F wraps, without
    /// qualifiers (for a wrapper of a const function object or of a
    /// reference to one, the type of the function object), so that the
    /// traits that forward to it find the specializations for that type.
    HPX_CXX_CORE_EXPORT template <typename F>
        requires(wrapping_function<F>)
    using wrapped_function_t =
        std::remove_cvref_t<typename wrapped_function_traits<F>::type>;

    /// The function object the wrapper \a f wraps.
    HPX_CXX_CORE_EXPORT template <typename F>
        requires(wrapping_function<F>)
    [[nodiscard]] constexpr wrapped_function_t<F> const& unwrap_function(
        F const& f) noexcept
    {
        return wrapped_function_traits<F>::unwrap(f);
    }

    /// The function object that does the work of a call of \a F, one wrapper
    /// further in. The traits that say what a function does (which operation
    /// or comparison it performs, whether it is an identity, see
    /// binary_operation_of, comparator_order and is_identity_projection) look
    /// through every wrapper this way.
    ///
    /// All wrappers that declare the function they wrap have one (see
    /// wrapped_function_traits). The wrappers of HPX that give a function a
    /// task size or a name (nano_task, timed_task, annotated_function, ...)
    /// specialize it instead of wrapped_function_traits: they do what the
    /// function they wrap does, but its size or its name is for them to say.
    /// The traits that give those (get_task_size, get_task_timing,
    /// get_function_annotation, ...) look through wrapping_function only, so
    /// that what is given to a wrapper wins over what the function inside has.
    ///
    /// A specialization has the members
    ///
    ///     using type = <the type of the function object>;
    ///     static type const& unwrap(F const& f) noexcept;
    HPX_CXX_CORE_EXPORT template <typename F, typename Enable = void>
    struct underlying_function
    {
    };

    template <typename F>
        requires(wrapping_function<F>)
    struct underlying_function<F> : wrapped_function_traits<F>
    {
    };

    /// Whether \a F is a wrapper that does what another function object does
    /// (see underlying_function). A qualified type is not, as for
    /// wrapping_function.
    HPX_CXX_CORE_EXPORT template <typename F>
    concept has_underlying_function =
        requires { typename underlying_function<F>::type; };

    /// The type of the function object one wrapper further in than \a F,
    /// without qualifiers (see wrapped_function_t).
    HPX_CXX_CORE_EXPORT template <typename F>
        requires(has_underlying_function<F>)
    using underlying_function_t =
        std::remove_cvref_t<typename underlying_function<F>::type>;

    /// The function object one wrapper further in than \a f.
    HPX_CXX_CORE_EXPORT template <typename F>
        requires(has_underlying_function<F>)
    [[nodiscard]] constexpr underlying_function_t<F> const&
    get_underlying_function(F const& f) noexcept
    {
        return underlying_function<F>::unwrap(f);
    }
}    // namespace hpx::traits
