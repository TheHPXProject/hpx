//  Copyright (c) 2017-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \page hpx::annotated_function
/// \headerfile hpx/functional.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
#include <hpx/modules/functional.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/threading_base/scoped_annotation.hpp>
#include <hpx/threading_base/thread_description.hpp>
#include <hpx/threading_base/thread_helpers.hpp>
#endif

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <string>
#include <type_traits>
#include <utility>
#endif

namespace hpx {

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        template <typename F>
        struct annotated_function
        {
            using fun_type = util::decay_unwrap_t<F>;

            annotated_function() noexcept
              : name_(nullptr)
            {
            }

            annotated_function(F const& f, char const* name)
              : f_(f)
              , name_(name)
            {
            }

            annotated_function(F&& f, char const* name)
              : f_(HPX_MOVE(f))
              , name_(name)
            {
            }

            template <typename... Ts>
            hpx::util::invoke_result_t<fun_type, Ts...> operator()(Ts&&... ts)
            {
                scoped_annotation annotate(get_function_annotation());
                return HPX_INVOKE(f_, HPX_FORWARD(Ts, ts)...);
            }

            template <typename Archive>
            void serialize(Archive& ar, unsigned int const /*version*/)
            {
                // clang-format off
                ar & f_;
                // clang-format on
            }

            ///////////////////////////////////////////////////////////////////
            /// \brief Returns the function address
            ///
            /// This function returns the passed function address.
            constexpr std::size_t get_function_address() const noexcept
            {
                return traits::get_function_address<fun_type>::call(f_);
            }

            ///////////////////////////////////////////////////////////////////
            /// \brief Returns the function annotation
            ///
            /// This function returns the function annotation, if it has a name
            /// it is returned; if name is empty the typeid is returned
            constexpr char const* get_function_annotation() const noexcept
            {
                return name_ ? name_ : typeid(f_).name();
            }

            constexpr fun_type const& get_bound_function() const noexcept
            {
                return f_;
            }

        private:
            fun_type f_;
            char const* name_;
        };
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename F>
    detail::annotated_function<std::decay_t<F>> annotated_function(
        F&& f, char const* name = nullptr)
    {
        using result_type = detail::annotated_function<std::decay_t<F>>;

        return result_type(HPX_FORWARD(F, f), name);
    }

    HPX_CXX_CORE_EXPORT template <typename F>
    detail::annotated_function<std::decay_t<F>> annotated_function(
        F&& f, std::string name)
    {
        using result_type = detail::annotated_function<std::decay_t<F>>;

        // Store string in a set to ensure it lives for the entire duration of
        // the task.
        char const* name_c_str =
            hpx::detail::store_function_annotation(HPX_MOVE(name));
        return result_type(HPX_FORWARD(F, f), name_c_str);
    }

#else
    ///////////////////////////////////////////////////////////////////////////
    /// \brief Returns a function annotated with the given annotation.
    ///
    /// Annotating includes setting the thread description per thread id.
    ///
    /// \param f Function to annotate
    HPX_CXX_CORE_EXPORT template <typename F>
    constexpr F&& annotated_function(F&& f, char const* = nullptr) noexcept
    {
        return HPX_FORWARD(F, f);
    }

    HPX_CXX_CORE_EXPORT template <typename F>
    constexpr F&& annotated_function(F&& f, std::string const&) noexcept
    {
        return HPX_FORWARD(F, f);
    }
#endif
}    // namespace hpx

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
namespace hpx::traits {

    // only the function is saved
    template <typename F>
    struct needs_preprocessing<hpx::detail::annotated_function<F>>
      : std::bool_constant<needs_preprocessing_v<hpx::util::decay_unwrap_t<F>>>
    {
    };
}    // namespace hpx::traits
#endif

#if defined(HPX_HAVE_THREAD_DESCRIPTION)

///////////////////////////////////////////////////////////////////////////
template <typename F>
struct hpx::traits::get_function_address<hpx::detail::annotated_function<F>>
{
    static constexpr std::size_t call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return f.get_function_address();
    }
};

template <typename F>
struct hpx::traits::get_function_annotation<hpx::detail::annotated_function<F>>
{
    static constexpr char const* call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return f.get_function_annotation();
    }
};

// The wrapper does what the function it wraps does. It doesn't declare it with
// wrapped_function_traits, the name given to it would lose against the one of
// that function.
template <typename F>
struct hpx::traits::underlying_function<hpx::detail::annotated_function<F>>
{
    using type = std::remove_cvref_t<
        typename hpx::detail::annotated_function<F>::fun_type>;

    [[nodiscard]] static constexpr type const& unwrap(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return f.get_bound_function();
    }
};

template <typename F, hpx::threads::task_size Size>
struct hpx::traits::get_task_size<hpx::detail::annotated_function<F>, Size>
  : get_task_size<typename hpx::detail::annotated_function<F>::fun_type, Size>
{
    [[nodiscard]] static constexpr threads::task_size call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_size<
            typename hpx::detail::annotated_function<F>::fun_type, Size>::call(f
                .get_bound_function());
    }
};

// The size of a call with given arguments is the one of the wrapped function
// too, which may be a builtin operation.
template <typename F, typename... Args>
struct hpx::traits::get_task_size_for<hpx::detail::annotated_function<F>,
    Args...>
{
    static constexpr threads::task_size value = get_task_size_for<
        std::remove_cvref_t<
            typename hpx::detail::annotated_function<F>::fun_type>,
        Args...>::value;

    [[nodiscard]] static constexpr threads::task_size call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_size_for<
            std::remove_cvref_t<
                typename hpx::detail::annotated_function<F>::fun_type>,
            Args...>::call(f.get_bound_function());
    }
};

template <typename F, typename... Args>
struct hpx::traits::get_task_timing_for<hpx::detail::annotated_function<F>,
    Args...>
{
    [[nodiscard]] static constexpr threads::task_size_and_time call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_timing_for<
            std::remove_cvref_t<
                typename hpx::detail::annotated_function<F>::fun_type>,
            Args...>::call(f.get_bound_function());
    }
};

template <typename F>
struct hpx::traits::is_transparent_builtin_operation<
    hpx::detail::annotated_function<F>>
  : is_transparent_builtin_operation<std::remove_cvref_t<
        typename hpx::detail::annotated_function<F>::fun_type>>
{
};

template <typename F>
struct hpx::traits::is_typed_builtin_operation<
    hpx::detail::annotated_function<F>>
  : is_typed_builtin_operation<std::remove_cvref_t<
        typename hpx::detail::annotated_function<F>::fun_type>>
{
};

template <typename F>
struct hpx::traits::is_memory_bound_builtin_operation<
    hpx::detail::annotated_function<F>>
  : is_memory_bound_builtin_operation<std::remove_cvref_t<
        typename hpx::detail::annotated_function<F>::fun_type>>
{
};

template <typename F>
struct hpx::traits::get_task_time<hpx::detail::annotated_function<F>>
{
    [[nodiscard]] static constexpr hpx::chrono::picoseconds call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_time<
            typename hpx::detail::annotated_function<F>::fun_type>::call(f
                .get_bound_function());
    }
};

template <typename F>
struct hpx::traits::get_task_bytes<hpx::detail::annotated_function<F>>
{
    [[nodiscard]] static constexpr std::size_t call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_bytes<
            typename hpx::detail::annotated_function<F>::fun_type>::call(f
                .get_bound_function());
    }
};

template <typename F>
struct hpx::traits::get_task_bytes_factor<hpx::detail::annotated_function<F>>
{
    [[nodiscard]] static constexpr float call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_bytes_factor<
            typename hpx::detail::annotated_function<F>::fun_type>::call(f
                .get_bound_function());
    }
};

template <typename F>
struct hpx::traits::get_task_footprint<hpx::detail::annotated_function<F>>
{
    [[nodiscard]] static constexpr std::size_t call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_footprint<
            typename hpx::detail::annotated_function<F>::fun_type>::call(f
                .get_bound_function());
    }
};

template <typename F>
struct hpx::traits::get_task_operations_time<hpx::detail::annotated_function<F>>
{
    [[nodiscard]] static constexpr hpx::chrono::picoseconds call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_operations_time<
            typename hpx::detail::annotated_function<F>::fun_type>::call(f
                .get_bound_function());
    }
};

template <typename F>
struct hpx::traits::get_task_core_cost<hpx::detail::annotated_function<F>>
{
    [[nodiscard]] static constexpr std::chrono::nanoseconds call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_task_core_cost<
            typename hpx::detail::annotated_function<F>::fun_type>::call(f
                .get_bound_function());
    }
};

template <typename F, hpx::threads::thread_stacksize Default>
struct hpx::traits::get_stack_size<hpx::detail::annotated_function<F>, Default>
  : get_stack_size<typename hpx::detail::annotated_function<F>::fun_type,
        Default>
{
    [[nodiscard]] static constexpr threads::thread_stacksize call(
        hpx::detail::annotated_function<F> const& f) noexcept
    {
        return get_stack_size<
            typename hpx::detail::annotated_function<F>::fun_type,
            Default>::call(f.get_bound_function());
    }
};

#endif
