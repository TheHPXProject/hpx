//  Copyright (c) 2018-2019 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file function_ref.hpp
/// \page hpx::function_ref
/// \headerfile hpx/functional.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/functional/detail/empty_function.hpp>
#include <hpx/functional/detail/vtable/callable_vtable.hpp>
#include <hpx/functional/detail/vtable/vtable.hpp>
#include <hpx/functional/reference_wrapper.hpp>
#include <hpx/functional/traits/get_function_address.hpp>
#include <hpx/functional/traits/get_function_annotation.hpp>
#include <hpx/modules/tag_invoke.hpp>
#include <hpx/modules/tracing.hpp>

#include <cstddef>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#endif

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    /// \brief \c function_ref class is a vocabulary type with reference
    ///        semantics for passing entities to call.
    /// \details An example use case that benefits from higher-order functions
    ///          is \c retry(n,f) which attempts to call \c f up to \c n times
    ///          synchronously until success. This example might model the
    ///          real-world scenario of repeatedly querying a flaky web service.
    ///          \code
    ///          using payload = std::optional< /* ... */ >;
    ///          // Repeatedly invokes `action` up to `times` repetitions.
    ///          // Immediately returns if `action` returns a valid `payload`.
    ///          // Returns `std::nullopt` otherwise.
    ///          payload retry(size_t times, /* ????? */ action);
    ///          \endcode
    ///          The passed-in action should be a callable entity that takes no
    ///          arguments and returns a payload. This can be done with function
    ///          pointers, \c hpx::function or a template but it is much simpler
    ///          with \c function_ref as seen below:
    ///          \code
    ///          payload retry(size_t times, function_ref<payload()> action);
    ///          \endcode
    HPX_CXX_CORE_EXPORT template <typename Sig>
    class function_ref;

    namespace util::detail {

        template <typename T>
        struct is_reference_wrapper : std::false_type
        {
        };

        template <typename T>
        struct is_reference_wrapper<std::reference_wrapper<T>> : std::true_type
        {
        };

        template <typename T>
        struct is_reference_wrapper<hpx::reference_wrapper<T>>
          : std::bool_constant<!traits::needs_reference_semantics_v<T>>
        {
        };

        template <typename T>
        inline constexpr bool is_reference_wrapper_v =
            is_reference_wrapper<std::remove_cv_t<T>>::value;

        template <typename T>
        [[nodiscard]] void* to_void_ptr(T* p) noexcept
        {
            if constexpr (std::is_function_v<T>)
            {
                return reinterpret_cast<void*>(p);
            }
            else
            {
                return const_cast<void*>(static_cast<void const*>(p));
            }
        }

        template <typename Sig>
        struct function_ref_vtable
          : callable_vtable<Sig>
          , callable_info_vtable
        {
            template <typename T>
            explicit constexpr function_ref_vtable(construct_vtable<T>) noexcept
              : callable_vtable<Sig>(construct_vtable<T>())
              , callable_info_vtable(construct_vtable<T>())
            {
            }
        };

        ///////////////////////////////////////////////////////////////////////
        template <typename F>
        [[nodiscard]] constexpr bool is_empty_function_ptr(F* fp) noexcept
        {
            return fp == nullptr;
        }

        template <typename T, typename C>
        [[nodiscard]] constexpr bool is_empty_function_ptr(T C::* mp) noexcept
        {
            return mp == nullptr;
        }

        template <typename F>
        [[nodiscard]] constexpr bool is_empty_function_ptr(F const&) noexcept
        {
            return false;
        }
    }    // namespace util::detail

    ///////////////////////////////////////////////////////////////////////////
    template <typename R, typename... Ts>
    class function_ref<R(Ts...)>
    {
        using VTable = util::detail::function_ref_vtable<R(Ts...)>;

    public:
        template <typename F, typename FD = std::decay_t<F>,
            typename Enable =
                std::enable_if_t<!std::is_same_v<FD, function_ref> &&
                    is_invocable_r_v<R, F&, Ts...>>>
        function_ref(F&& f)
          : object(nullptr)
        {
            assign(HPX_FORWARD(F, f));
        }

        function_ref(function_ref const& other) noexcept
          : vptr(other.vptr)
          , object(other.object)
        {
        }

        template <typename F, typename FD = std::decay_t<F>,
            typename Enable =
                std::enable_if_t<!std::is_same_v<FD, function_ref> &&
                    is_invocable_r_v<R, F&, Ts...>>>
        function_ref& operator=(F&& f)
        {
            assign(HPX_FORWARD(F, f));
            return *this;
        }

        // NOLINTNEXTLINE(bugprone-unhandled-self-assignment)
        function_ref& operator=(function_ref const& other) noexcept
        {
            vptr = other.vptr;
            object = other.object;
            return *this;
        }

        template <typename F, typename T = std::remove_reference_t<F>,
            typename Enable = std::enable_if_t<!std::is_pointer_v<T> &&
                !util::detail::is_reference_wrapper_v<T>>>
        void assign(F&& f) noexcept
        {
            HPX_ASSERT(!util::detail::is_empty_function_ptr(f));
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            vptr = get_vtable<T>();
#else
            vptr = get_vtable<T>()->invoke;
#endif
            object = util::detail::to_void_ptr(std::addressof(f));
        }

        template <typename T>
        void assign(std::reference_wrapper<T> f_ref) noexcept
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            vptr = get_vtable<T>();
#else
            vptr = get_vtable<T>()->invoke;
#endif
            object = util::detail::to_void_ptr(std::addressof(f_ref.get()));
        }

        template <typename T>
        void assign(T* f_ptr) noexcept
        {
            HPX_ASSERT(f_ptr != nullptr);
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            vptr = get_vtable<T>();
#else
            vptr = get_vtable<T>()->invoke;
#endif
            object = util::detail::to_void_ptr(f_ptr);
        }

        void swap(function_ref& f) noexcept
        {
            std::swap(vptr, f.vptr);
            std::swap(object, f.object);    // swap
        }

        HPX_FORCEINLINE R operator()(Ts... vs) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            return vptr->invoke(object, HPX_FORWARD(Ts, vs)...);
#else
            return vptr(object, HPX_FORWARD(Ts, vs)...);
#endif
        }

        [[nodiscard]] std::size_t get_function_address() const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            return vptr->get_function_address(object);
#else
            return 0;
#endif
        }

        [[nodiscard]] char const* get_function_annotation() const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            // null for a function of a type that can't have a name
            auto const get = vptr->get_function_annotation;
            return get != nullptr ? get(object) : nullptr;
#else
            return nullptr;
#endif
        }

        [[nodiscard]] hpx::tracing::annotation_handle
        get_function_annotation_tracing() const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            return vptr->get_function_annotation_tracing(object);
#else
            return {};
#endif
        }

    private:
        template <typename T>
        [[nodiscard]] static constexpr VTable const* get_vtable() noexcept
        {
            return util::detail::get_vtable<VTable, T>();
        }

    protected:
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        VTable const* vptr;
#else
        R (*vptr)(void*, Ts&&...);
#endif
        void* object;
    };
}    // namespace hpx

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
///////////////////////////////////////////////////////////////////////////////
namespace hpx::traits {

    template <typename Sig>
    struct get_function_address<hpx::function_ref<Sig>>
    {
        [[nodiscard]] static constexpr std::size_t call(
            hpx::function_ref<Sig> const& f) noexcept
        {
            return f.get_function_address();
        }
    };

    template <typename Sig>
    struct get_function_annotation<hpx::function_ref<Sig>>
    {
        [[nodiscard]] static constexpr char const* call(
            hpx::function_ref<Sig> const& f) noexcept
        {
            return f.get_function_annotation();
        }
    };

    template <typename Sig>
    struct get_function_annotation_tracing<hpx::function_ref<Sig>>
    {
        [[nodiscard]] static hpx::tracing::annotation_handle call(
            hpx::function_ref<Sig> const& f) noexcept
        {
            return f.get_function_annotation_tracing();
        }
    };
}    // namespace hpx::traits
#endif
