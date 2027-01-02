//  Copyright (c) 2011-2012 Thomas Heller
//  Copyright (c) 2013-2019 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file bind_front.hpp
/// \page hpx::bind_front
/// \headerfile hpx/functional.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/functional/one_shot.hpp>
#include <hpx/functional/traits/get_function_address.hpp>
#include <hpx/functional/traits/get_function_annotation.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/tag_invoke.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::detail {

    template <typename F, typename Ts, typename... Us>
    struct invoke_bound_front_result;

    template <typename F, typename... Ts, typename... Us>
    struct invoke_bound_front_result<F, util::pack<Ts...>, Us...>
      : util::invoke_result<F, Ts..., Us...>
    {
    };

    template <typename F, typename Ts, typename... Us>
    using invoke_bound_front_result_t =
        typename invoke_bound_front_result<F, Ts, Us...>::type;

    ///////////////////////////////////////////////////////////////////////
    template <typename F, typename Is, typename... Ts>
    class bound_front;

    template <typename F, std::size_t... Is, typename... Ts>
    class bound_front<F, util::index_pack<Is...>, Ts...>
    {
    public:
        bound_front() = default;    // needed for serialization

        template <typename F_, typename... Ts_,
            typename = std::enable_if_t<std::is_constructible_v<F, F_>>>
        constexpr explicit bound_front(F_&& f, Ts_&&... vs)
          : _f(HPX_FORWARD(F_, f))
          , _args(std::piecewise_construct, HPX_FORWARD(Ts_, vs)...)
        {
        }

#if !defined(__NVCC__) && !defined(__CUDACC__)
        bound_front(bound_front const&) = default;
        bound_front(bound_front&&) = default;
#else
        constexpr HPX_HOST_DEVICE bound_front(bound_front const& other)
          : _f(other._f)
          , _args(other._args)
        {
        }

        constexpr HPX_HOST_DEVICE bound_front(bound_front&& other)
          : _f(HPX_MOVE(other._f))
          , _args(HPX_MOVE(other._args))
        {
        }
#endif

        bound_front& operator=(bound_front const&) = delete;
        bound_front& operator=(bound_front&&) = delete;

        ~bound_front() = default;

        template <typename... Us>
        constexpr HPX_HOST_DEVICE
            invoke_bound_front_result_t<F&, util::pack<Ts&...>, Us&&...>
            operator()(Us&&... vs) &
        {
            return HPX_INVOKE(
                _f, _args.template get<Is>()..., HPX_FORWARD(Us, vs)...);
        }

        template <typename... Us>
        constexpr HPX_HOST_DEVICE invoke_bound_front_result_t<F const&,
            util::pack<Ts const&...>, Us&&...>
        operator()(Us&&... vs) const&
        {
            return HPX_INVOKE(
                _f, _args.template get<Is>()..., HPX_FORWARD(Us, vs)...);
        }

        template <typename... Us>
        constexpr HPX_HOST_DEVICE
            invoke_bound_front_result_t<F&&, util::pack<Ts&&...>, Us&&...>
            operator()(Us&&... vs) &&
        {
            return HPX_INVOKE(HPX_MOVE(_f),
                HPX_MOVE(_args).template get<Is>()..., HPX_FORWARD(Us, vs)...);
        }

        template <typename... Us>
        constexpr HPX_HOST_DEVICE invoke_bound_front_result_t<F const&&,
            util::pack<Ts const&&...>, Us&&...>
        operator()(Us&&... vs) const&&
        {
            return HPX_INVOKE(HPX_MOVE(_f),
                HPX_MOVE(_args).template get<Is>()..., HPX_FORWARD(Us, vs)...);
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const /*version*/)
        {
            // clang-format off
                ar & _f;
                ar & _args;
            // clang-format on
        }

        // the bound argument I, for code that recognizes bound functions
        // (for instance the datapar kernels of the algorithms, see
        // hpx::parallel::detail::datapar_bound_comparison)
        template <std::size_t I>
        [[nodiscard]] constexpr auto const& get_bound_argument() const noexcept
        {
            return _args.template get<I>();
        }

        [[nodiscard]] constexpr std::size_t get_function_address()
            const noexcept
        {
            return traits::get_function_address<F>::call(_f);
        }

        [[nodiscard]] constexpr char const* get_function_annotation()
            const noexcept
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            return traits::get_function_annotation<F>::call(_f);
#else
            return nullptr;
#endif
        }

        [[nodiscard]] hpx::tracing::annotation_handle
        get_function_annotation_tracing() const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            return traits::get_function_annotation_tracing<F>::call(_f);
#else
            static auto sh =
                hpx::tracing::create_annotation_handle("bound_front");
            return sh;
#endif
        }

        template <threads::task_size Size = threads::task_size::unknown>
        [[nodiscard]] constexpr threads::task_size get_task_size()
            const noexcept
        {
            return traits::get_task_size<F, Size>::call(_f);
        }

        // the size of a call with arguments of the types Args: of the bound
        // function called with the bound values (first) and the arguments
        template <typename... Args>
        [[nodiscard]] constexpr threads::task_size get_task_size_for()
            const noexcept
        {
            return traits::get_task_size_for<F, Ts const&..., Args...>::call(
                _f);
        }

        template <typename... Args>
        [[nodiscard]] constexpr threads::task_size_and_time
        get_task_timing_for() const noexcept
        {
            return traits::get_task_timing_for<F, Ts const&..., Args...>::call(
                _f);
        }

        [[nodiscard]] constexpr threads::task_size_and_time get_task_timing()
            const noexcept
        {
            return traits::get_task_timing<F>::call(_f);
        }

        template <threads::thread_stacksize Default =
                      threads::thread_stacksize::unknown>
        [[nodiscard]] constexpr threads::thread_stacksize get_stack_size()
            const noexcept
        {
            return traits::get_stack_size<F, Default>::call(_f);
        }

    private:
        F _f;
        util::member_pack_for<Ts...> _args;
    };
}    // namespace hpx::detail

namespace hpx {

    /// \brief Function template \c bind_front generates a forwarding call wrapper
    ///        for \c f. Calling this wrapper is equivalent to invoking \c f with its
    ///        first \c sizeof...(Ts) parameters bound to \c vs.
    ///
    /// \param f    Callable object (function object, pointer to function,
    ///             reference to function, pointer to member function, or pointer
    ///             to data member) that will be bound to some arguments
    /// \param vs   list of the arguments to bind to the first or \c sizeof...(Ts)
    ///             parameters of \c f
    /// \returns    A function object of type \c T that is unspecified, except that
    ///             the types of objects returned by two calls to \c hpx::bind_front
    ///             with the same arguments are the same.
    HPX_CXX_CORE_EXPORT template <typename F, typename... Ts>
    constexpr detail::bound_front<std::decay_t<F>,
        util::make_index_pack_t<sizeof...(Ts)>, util::decay_unwrap_t<Ts>...>
    bind_front(F&& f, Ts&&... vs)
    {
        using result_type = detail::bound_front<std::decay_t<F>,
            util::make_index_pack_t<sizeof...(Ts)>,
            util::decay_unwrap_t<Ts>...>;

        return result_type(HPX_FORWARD(F, f), HPX_FORWARD(Ts, vs)...);
    }

    // nullary functions do not need to be bound again
    HPX_CXX_CORE_EXPORT template <typename F>
    constexpr std::decay_t<F> bind_front(F&& f)    //-V524
    {
        return HPX_FORWARD(F, f);
    }
}    // namespace hpx

///////////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
namespace hpx::traits {

    ///////////////////////////////////////////////////////////////////////////
    template <typename F, typename... Ts>
    struct get_function_address<hpx::detail::bound_front<F, Ts...>>
    {
        [[nodiscard]] static constexpr std::size_t call(
            hpx::detail::bound_front<F, Ts...> const& f) noexcept
        {
            return f.get_function_address();
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    template <typename F, typename... Ts>
    struct get_function_annotation<hpx::detail::bound_front<F, Ts...>>
    {
        [[nodiscard]] static constexpr char const* call(
            hpx::detail::bound_front<F, Ts...> const& f) noexcept
        {
            return f.get_function_annotation();
        }
    };

    template <typename F, typename... Ts>
    struct get_function_annotation_tracing<hpx::detail::bound_front<F, Ts...>>
    {
        [[nodiscard]] static hpx::tracing::annotation_handle call(
            hpx::detail::bound_front<F, Ts...> const& f) noexcept
        {
            return f.get_function_annotation_tracing();
        }
    };
}    // namespace hpx::traits
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::traits {

    // a bound function runs as long as the function it calls
    template <threads::task_size Size, typename F, typename... Ts>
    struct get_task_size<hpx::detail::bound_front<F, Ts...>, Size>
      : get_task_size<F, Size>
    {
        [[nodiscard]] static constexpr threads::task_size call(
            hpx::detail::bound_front<F, Ts...> const& f) noexcept
        {
            return f.template get_task_size<Size>();
        }
    };

    // a bound function called with arguments has the size of the function
    // it calls with the bound values and these arguments (for instance a
    // builtin comparison bound to a value, see get_task_size_for)
    template <typename F, std::size_t... Is, typename... Ts, typename... Args>
        requires(sizeof...(Args) != 0)
    struct get_task_size_for<
        hpx::detail::bound_front<F, hpx::util::index_pack<Is...>, Ts...>,
        Args...>
    {
        static constexpr threads::task_size value =
            get_task_size_for<F, Ts const&..., Args...>::value;

        [[nodiscard]] static constexpr threads::task_size call(
            hpx::detail::bound_front<F, hpx::util::index_pack<Is...>,
                Ts...> const& f) noexcept
        {
            return f.template get_task_size_for<Args...>();
        }
    };

    template <typename F, std::size_t... Is, typename... Ts, typename... Args>
        requires(sizeof...(Args) != 0)
    struct get_task_timing_for<
        hpx::detail::bound_front<F, hpx::util::index_pack<Is...>, Ts...>,
        Args...>
    {
        [[nodiscard]] static constexpr threads::task_size_and_time call(
            hpx::detail::bound_front<F, hpx::util::index_pack<Is...>,
                Ts...> const& f) noexcept
        {
            return f.template get_task_timing_for<Args...>();
        }
    };

    // the timing of the function it calls, the size may have been given for the
    // wrapper
    template <typename F, typename... Ts>
    struct get_task_timing<hpx::detail::bound_front<F, Ts...>>
    {
        [[nodiscard]] static constexpr threads::task_size_and_time call(
            hpx::detail::bound_front<F, Ts...> const& f) noexcept
        {
            threads::task_size_and_time timing = f.get_task_timing();
            timing.size =
                get_task_size<hpx::detail::bound_front<F, Ts...>>::call(f);
            return timing;
        }
    };

    // a builtin operation that costs about the bytes of its operands, bound
    // to values of builtin types (for instance a comparison with a value),
    // costs about the bytes of the arguments it is called with
    template <typename F, std::size_t... Is, typename... Ts>
    struct is_memory_bound_builtin_operation<
        hpx::detail::bound_front<F, hpx::util::index_pack<Is...>, Ts...>>
      : std::bool_constant<is_memory_bound_builtin_operation<F>::value &&
            (detail::builtin_operand<Ts> && ...)>
    {
    };

    // the stack size is the one of the function it calls
    template <threads::thread_stacksize Default, typename F, typename... Ts>
    struct get_stack_size<hpx::detail::bound_front<F, Ts...>, Default>
      : get_stack_size<F, Default>
    {
        [[nodiscard]] static constexpr threads::thread_stacksize call(
            hpx::detail::bound_front<F, Ts...> const& f) noexcept
        {
            return f.template get_stack_size<Default>();
        }
    };
}    // namespace hpx::traits

///////////////////////////////////////////////////////////////////////////////
namespace hpx::serialization {

    // serialization of the bound_front object
    HPX_CXX_CORE_EXPORT template <typename Archive, typename F, typename... Ts>
    void serialize(Archive& ar, ::hpx::detail::bound_front<F, Ts...>& bound,
        unsigned int const version = 0)
    {
        bound.serialize(ar, version);
    }
}    // namespace hpx::serialization

namespace hpx::traits {

    // the callable and the bound arguments
    template <typename F, std::size_t... Is, typename... Ts>
    struct needs_preprocessing<
        hpx::detail::bound_front<F, hpx::util::index_pack<Is...>, Ts...>>
      : std::bool_constant<detail::any_needs_preprocessing_v<F, Ts...>>
    {
    };
}    // namespace hpx::traits
