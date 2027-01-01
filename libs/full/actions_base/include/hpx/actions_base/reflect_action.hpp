//  Copyright (c) 2026 Priyanshi Sharma
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file reflect_action.hpp
/// \brief Reflection-based action definition for HPX remote operations.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_CXX26_REFLECTION)

#include <hpx/actions_base/basic_action.hpp>
#include <hpx/actions_base/component_action.hpp>
#include <hpx/actions_base/detail/invocation_count_registry.hpp>
#include <hpx/actions_base/plain_action.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <meta>
#include <string>
#include <type_traits>
#endif

namespace hpx::actions {

    /// \cond NOINTERNAL
    namespace detail {
        /// Strips cv/ref/noexcept qualifiers from a (possibly qualified)
        /// member function type, producing the plain "R(Args...)" form
        /// that matches basic_action's partial specialization. Member
        /// function reflections carry these qualifiers in their type_of()
        /// (e.g. "R(Args...) const"), but basic_action only has a partial
        /// specialization for the unqualified signature.
        template <typename T>
        struct unqualify_function_type
        {
            using type = T;
        };

        template <typename R, typename... Args>
        struct unqualify_function_type<R(Args...) const>
        {
            using type = R(Args...);
        };

        template <typename R, typename... Args>
        struct unqualify_function_type<R(Args...) volatile>
        {
            using type = R(Args...);
        };

        template <typename R, typename... Args>
        struct unqualify_function_type<R(Args...) const volatile>
        {
            using type = R(Args...);
        };

        template <typename R, typename... Args>
        struct unqualify_function_type<R(Args...) noexcept>
        {
            using type = R(Args...);
        };

        template <typename R, typename... Args>
        struct unqualify_function_type<R(Args...) const noexcept>
        {
            using type = R(Args...);
        };

        template <typename R, typename... Args>
        struct unqualify_function_type<R(Args...) volatile noexcept>
        {
            using type = R(Args...);
        };

        template <typename R, typename... Args>
        struct unqualify_function_type<R(Args...) const volatile noexcept>
        {
            using type = R(Args...);
        };

        template <typename T>
        using unqualify_function_type_t =
            typename unqualify_function_type<T>::type;

        /// Helper to extract function type from reflection for use
        /// as basic_action template argument (two-step workaround for
        /// GCC/Clang restriction on splice expressions as template args).
        template <std::meta::info F>
        struct reflect_action_base
        {
            using func_type =
                unqualify_function_type_t<typename[:std::meta::type_of(F):]>;
            static constexpr std::size_t arity =
                std::meta::parameters_of(F).size();
        };

        /// Helper to extract component type and function type from a member
        /// function reflection for use as basic_action template arguments.
        template <std::meta::info F>
        struct reflect_component_action_base
        {
            using func_type =
                unqualify_function_type_t<typename[:std::meta::type_of(F):]>;
            using component_type = [:std::meta::parent_of(F):];
        };
    }    // namespace detail
    /// \endcond

    /// \brief Reflection-based component action template.
    ///
    /// Replaces HPX_DEFINE_COMPONENT_ACTION with a single line:
    ///
    /// \code
    /// // Old:
    /// HPX_DEFINE_COMPONENT_ACTION(server, compute, compute_action)
    ///
    /// // New:
    /// HPX_COMPONENT_ACTION(server, compute, compute_action);
    /// \endcode
    ///
    /// \tparam F       A std::meta::info reflection of a member function.
    /// \tparam Derived CRTP derived type (defaults to void).
    template <std::meta::info F,
        typename Component =
            typename detail::reflect_component_action_base<F>::component_type,
        typename Derived = void>
        requires(std::meta::is_function(F) && std::meta::is_class_member(F))
    struct reflect_component_action
      : basic_action<Component,
            typename detail::reflect_component_action_base<F>::func_type,
            detail::action_type_t<
                reflect_component_action<F, Component, Derived>, Derived>>
    {
    public:
        static constexpr std::size_t arity = std::meta::parameters_of(F).size();

#if defined(HPX_HAVE_CXX26_REFLECTION_ANNOTATIONS)
        // The member function can give the action a size with an annotation,
        // for instance [[=hpx::task_size::small_]]. HPX_ACTION_HAS_TASK_SIZE
        // on the action, the type the component action macros name, wins.
        static constexpr threads::task_size function_task_size() noexcept
        {
            return hpx::traits::detail::annotated_function_task_size<F>();
        }
#endif

        static std::string get_action_name(naming::address_type lva)
        {
            return hpx::util::format("component action({}) lva({})",
                hpx::util::qualified_name_of_entity<F>::get(), lva);
        }

        /// The address of the reflected member function, which names it to
        /// tools that are only given an address.
        static std::size_t get_function_address() noexcept
        {
            return hpx::traits::get_function_address<decltype(&[:F:])>::call(
                &[:F:]);
        }

        /// Invokes the reflected member function on the component located
        /// at \a lva, mirroring component_action.hpp's action::invoke.
        template <typename... Ts>
        static auto invoke(naming::address_type lva,
            naming::component_type comptype, Ts&&... vs)
        {
            using result_type = [:std::meta::return_type_of(F):];
            reflect_component_action::increment_invocation_count();
            return detail::component_invoke<Component, result_type>(
                lva, comptype, &[:F:], HPX_FORWARD(Ts, vs)...);
        }

        static detail::register_action_invocation_count<
            detail::action_type_t<reflect_component_action, Derived>>
            invocation_count_registrar_;
    };

    template <std::meta::info F, typename Component, typename Derived>
        requires(std::meta::is_function(F) && std::meta::is_class_member(F))
    detail::register_action_invocation_count<detail::action_type_t<
        reflect_component_action<F, Component, Derived>, Derived>>
        reflect_component_action<F, Component,
            Derived>::invocation_count_registrar_;

    /// \brief Reflection-based direct component action template.
    ///
    /// Like reflect_component_action, but executes the reflected member
    /// function directly on the calling thread instead of spawning a new
    /// thread, mirroring the relationship between basic_action's action
    /// and direct_action.
    ///
    /// \tparam F       A std::meta::info reflection of a member function.
    /// \tparam Derived CRTP derived type (defaults to void).
    template <std::meta::info F,
        typename Component =
            typename detail::reflect_component_action_base<F>::component_type,
        typename Derived = void>
        requires(std::meta::is_function(F) && std::meta::is_class_member(F))
    struct reflect_component_direct_action
      : reflect_component_action<F, Component,
            detail::action_type_t<
                reflect_component_direct_action<F, Component, Derived>,
                Derived>>
    {
        using direct_execution = std::true_type;

        static constexpr actions::action_flavor get_action_type() noexcept
        {
            return actions::action_flavor::direct_action;
        }

        static detail::register_action_invocation_count<
            detail::action_type_t<reflect_component_direct_action, Derived>>
            invocation_count_registrar_;
    };
    template <std::meta::info F, typename Component, typename Derived>
        requires(std::meta::is_function(F) && std::meta::is_class_member(F))
    detail::register_action_invocation_count<detail::action_type_t<
        reflect_component_direct_action<F, Component, Derived>, Derived>>
        reflect_component_direct_action<F, Component,
            Derived>::invocation_count_registrar_;

/// \brief Convenience macro for component actions.
/// Usage: HPX_COMPONENT_ACTION(component, func, action_name)
/// The action is passed as Derived, so that its derived_type is the action
/// and macros like HPX_ACTION_HAS_PRIORITY apply.
/// The factory of the action is registered by the code that sends it. An
/// executable that only receives the action needs HPX_REGISTER_ACTION, or
/// HPX_REGISTER_ACTION_ID instead, but never both.
#define HPX_COMPONENT_ACTION(component, func, name)                            \
    struct name                                                                \
      : ::hpx::actions::reflect_component_action<^^component::func,            \
            typename ::hpx::actions::detail::reflect_component_action_base<    \
                ^^component::func>::component_type,                            \
            name>                                                              \
    {                                                                          \
    } /**/
/// \brief Convenience macro for direct component actions.
/// Usage: HPX_COMPONENT_DIRECT_ACTION(component, func, action_name)
/// The factory of the action is registered by the code that sends it. An
/// executable that only receives the action needs HPX_REGISTER_ACTION, or
/// HPX_REGISTER_ACTION_ID instead, but never both.
#define HPX_COMPONENT_DIRECT_ACTION(component, func, name)                     \
    struct name                                                                \
      : ::hpx::actions::reflect_component_direct_action<^^component::func,     \
            typename ::hpx::actions::detail::reflect_component_action_base<    \
                ^^component::func>::component_type,                            \
            name>                                                              \
    {                                                                          \
    } /**/
/// \brief Convenience macro for direct plain actions.
/// Usage: HPX_DIRECT_ACTION(func, action_name)
/// The factory of the action is registered by the code that sends it. An
/// executable that only receives the action needs HPX_REGISTER_ACTION, or
/// HPX_REGISTER_ACTION_ID instead, but never both.
#define HPX_DIRECT_ACTION(func, name)                                          \
    using name = ::hpx::actions::reflect_direct_action<^^func>; /**/

    /// \brief Reflection-based action template.
    ///
    /// reflect_action<F> integrates with HPX's action system by inheriting
    /// from basic_action<detail::plain_function, R(Ps...), reflect_action<F>>.
    /// All properties are derived automatically from the reflected function F.
    /// The invocation counts are registered by a static member. The factory
    /// of the action is registered by the code that sends it. An executable
    /// that only receives the action needs HPX_REGISTER_ACTION, or
    /// HPX_REGISTER_ACTION_ID instead, but never both.
    ///
    /// \tparam F  A std::meta::info reflection of a free function.
    /// \tparam Derived  Derived type for CRTP extensibility (default: void).
    template <std::meta::info F, typename Derived = void>
        requires(std::meta::is_namespace_member(F) && std::meta::is_function(F))
    struct reflect_action
      : basic_action<hpx::actions::detail::plain_function,
            typename detail::reflect_action_base<F>::func_type,
            detail::action_type_t<reflect_action<F, Derived>, Derived>>
    {
        /// The function type (e.g. int(double, double))
        using func_type = [:std::meta::type_of(F):];

        /// The function pointer type (e.g. int(*)(double, double))
        using func_ptr_type = std::add_pointer_t<func_type>;

        /// The actual function pointer
        static constexpr func_ptr_type func_ptr = [:F:];

#if defined(HPX_HAVE_CXX26_REFLECTION_ANNOTATIONS)
        // The function can give the action a size with an annotation, for
        // instance [[=hpx::task_size::small_]]. HPX_ACTION_HAS_TASK_SIZE on
        // the action, reflect_action<F> or the type HPX_PLAIN_ACTION names,
        // wins.
        static constexpr threads::task_size function_task_size() noexcept
        {
            return hpx::traits::detail::annotated_function_task_size<F>();
        }
#endif

        /// Returns the action name in HPX format:
        /// "plain action(app::compute(std::int32_t))"
        static std::string get_action_name(
            naming::address::address_type /*lva*/)
        {
            return hpx::actions::detail::make_plain_action_name(
                std::string_view(
                    hpx::util::qualified_name_of_entity<F>::get()));
        }

        /// The address of the reflected function, which names it to tools
        /// that are only given an address.
        static std::size_t get_function_address() noexcept
        {
            return hpx::traits::get_function_address<func_ptr_type>::call(
                func_ptr);
        }

        /// Invokes the reflected function with the given arguments.
        template <typename... Ts>
        static auto invoke(naming::address::address_type /*lva*/,
            naming::address::component_type /*comptype*/, Ts&&... vs)
        {
            using base_t = basic_action<hpx::actions::detail::plain_function,
                typename detail::reflect_action_base<F>::func_type,
                detail::action_type_t<reflect_action, Derived>>;
            base_t::increment_invocation_count();
            return func_ptr(HPX_FORWARD(Ts, vs)...);
        }

        /// Registers the invocation counts of the action.
        static detail::register_action_invocation_count<
            detail::action_type_t<reflect_action, Derived>>
            invocation_count_registrar_;
    };

    /// \cond NOINTERNAL
    template <std::meta::info F, typename Derived>
        requires(std::meta::is_namespace_member(F) && std::meta::is_function(F))
    detail::register_action_invocation_count<
        detail::action_type_t<reflect_action<F, Derived>, Derived>>
        reflect_action<F, Derived>::invocation_count_registrar_;
    /// \endcond

    /// \brief Reflection-based direct plain action template.
    ///
    /// Like reflect_action, but executes the reflected function
    /// directly on the calling thread instead of spawning a new
    /// thread, mirroring the relationship between basic_action's
    /// action and direct_action.
    ///
    /// \tparam F       A std::meta::info reflection of a free function.
    /// \tparam Derived CRTP derived type (defaults to void).
    template <std::meta::info F, typename Derived = void>
        requires(std::meta::is_namespace_member(F) && std::meta::is_function(F))
    struct reflect_direct_action
      : reflect_action<F,
            detail::action_type_t<reflect_direct_action<F, Derived>, Derived>>
    {
        using direct_execution = std::true_type;

        static constexpr actions::action_flavor get_action_type() noexcept
        {
            return actions::action_flavor::direct_action;
        }

        static detail::register_action_invocation_count<
            detail::action_type_t<reflect_direct_action, Derived>>
            invocation_count_registrar_;
    };
    /// \cond NOINTERNAL
    template <std::meta::info F, typename Derived>
        requires(std::meta::is_namespace_member(F) && std::meta::is_function(F))
    detail::register_action_invocation_count<
        detail::action_type_t<reflect_direct_action<F, Derived>, Derived>>
        reflect_direct_action<F, Derived>::invocation_count_registrar_;
    /// \endcond

}    // namespace hpx::actions

#endif    // HPX_HAVE_CXX26_REFLECTION
