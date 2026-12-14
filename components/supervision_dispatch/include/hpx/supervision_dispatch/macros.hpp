//  Copyright (c) 2026 Apoorv Shah
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/supervision_dispatch/macros.hpp
/// \page HPX_REGISTER_FENCED_ACTION, HPX_REGISTER_FENCED_ACTION_DECLARATION,
///       HPX_REGISTER_ACTION_AND_FENCED,
///       HPX_REGISTER_ACTION_AND_FENCED_DECLARATION
/// \headerfile hpx/supervision_dispatch.hpp

/// \brief Registration macros for supervision fenced action wrappers.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/preprocessor.hpp>

///////////////////////////////////////////////////////////////////////////////
/// \def HPX_REGISTER_FENCED_ACTION_DECLARATION(...)
/// \brief Forward-declare the fenced action wrapper for an HPX action type.
///
/// Must be invoked at global namespace scope after
/// \c HPX_REGISTER_ACTION_DECLARATION for \p action, in all translation units
/// that register or dispatch the fenced action.
///
/// Supports one argument (\c HPX_REGISTER_FENCED_ACTION_DECLARATION(action))
/// when \p action is a plain identifier, or two arguments
/// (\c HPX_REGISTER_FENCED_ACTION_DECLARATION(action, actionname)) when
/// \p action is a template specialization or namespace-qualified type.
/// Template specializations containing commas (e.g. \c act<A, B>) must be
/// aliased to a comma-free type alias first.
#define HPX_REGISTER_FENCED_ACTION_DECLARATION(...)                            \
    HPX_PP_EXPAND(HPX_PP_CAT(HPX_REGISTER_FENCED_ACTION_DECLARATION_,          \
        HPX_PP_NARGS(__VA_ARGS__))(__VA_ARGS__))                               \
    /**/

#define HPX_REGISTER_FENCED_ACTION_DECLARATION_1(action)                       \
    HPX_REGISTER_FENCED_ACTION_DECLARATION_2(action, action)                   \
    /**/

#if defined(HPX_COMPUTE_DEVICE_CODE)
#define HPX_REGISTER_FENCED_ACTION_DECLARATION_2(action, actionname) /**/
#elif defined(HPX_HAVE_CXX26_REFLECTION)
#define HPX_REGISTER_FENCED_ACTION_DECLARATION_2(action, actionname) /**/
#else
#define HPX_REGISTER_FENCED_ACTION_DECLARATION_2(action, actionname)           \
    HPX_REGISTER_ACTION_DECLARATION(                                           \
        ::hpx::supervision::make_fenced_action_t<action>,                      \
        HPX_PP_CAT(fenced_, actionname))                                       \
    /**/
#endif

///////////////////////////////////////////////////////////////////////////////
/// \def HPX_REGISTER_FENCED_ACTION(...)
/// \brief Instantiate and register the fenced action wrapper for an HPX
///        action type in the current executable.
///
/// Must be invoked once per executable at global namespace scope (typically
/// alongside \c HPX_REGISTER_ACTION) for any action that may be received via
/// \c hpx::supervision::dispatch_work() from another locality or executable.
///
/// Supports one argument (\c HPX_REGISTER_FENCED_ACTION(action)) when
/// \p action is a plain identifier, or two arguments
/// (\c HPX_REGISTER_FENCED_ACTION(action, actionname)) when \p action is a
/// template specialization or namespace-qualified type. Template
/// specializations containing commas (e.g. \c act<A, B>) must be aliased to
/// a comma-free type alias first.
#define HPX_REGISTER_FENCED_ACTION(...)                                        \
    HPX_PP_EXPAND(HPX_PP_CAT(                                                  \
        HPX_REGISTER_FENCED_ACTION_, HPX_PP_NARGS(__VA_ARGS__))(__VA_ARGS__))  \
    /**/

#define HPX_REGISTER_FENCED_ACTION_1(action)                                   \
    HPX_REGISTER_FENCED_ACTION_2(action, action)                               \
    /**/

#if defined(HPX_COMPUTE_DEVICE_CODE)
#define HPX_REGISTER_FENCED_ACTION_2(action, actionname) /**/
#elif defined(HPX_HAVE_CXX26_REFLECTION)
#if defined(HPX_HAVE_NETWORKING)
#if defined(HPX_MSVC) || defined(HPX_MINGW)
#define HPX_REGISTER_FENCED_ACTION_2(action, actionname)                       \
    namespace hpx::actions {                                                   \
        template struct HPX_ALWAYS_EXPORT                                      \
            transfer_action<::hpx::supervision::make_fenced_action_t<action>>; \
        template struct HPX_ALWAYS_EXPORT transfer_continuation_action<        \
            ::hpx::supervision::make_fenced_action_t<action>>;                 \
    }                                                                          \
    /**/
#else
#define HPX_REGISTER_FENCED_ACTION_2(action, actionname)                       \
    namespace hpx::actions {                                                   \
        template struct transfer_action<                                       \
            ::hpx::supervision::make_fenced_action_t<action>>;                 \
        template struct transfer_continuation_action<                          \
            ::hpx::supervision::make_fenced_action_t<action>>;                 \
    }                                                                          \
    /**/
#endif
#else
#define HPX_REGISTER_FENCED_ACTION_2(action, actionname) /**/
#endif
#else
#define HPX_REGISTER_FENCED_ACTION_2(action, actionname)                       \
    HPX_REGISTER_ACTION(::hpx::supervision::make_fenced_action_t<action>,      \
        HPX_PP_CAT(fenced_, actionname))                                       \
    /**/
#endif

///////////////////////////////////////////////////////////////////////////////
/// \def HPX_REGISTER_ACTION_AND_FENCED_DECLARATION(...)
/// \brief Forward-declare both an HPX action and its fenced action wrapper.
///
/// Convenience macro equivalent to invoking
/// \c HPX_REGISTER_ACTION_DECLARATION(__VA_ARGS__) followed by
/// \c HPX_REGISTER_FENCED_ACTION_DECLARATION(__VA_ARGS__).
#define HPX_REGISTER_ACTION_AND_FENCED_DECLARATION(...)                        \
    HPX_REGISTER_ACTION_DECLARATION(__VA_ARGS__)                               \
    HPX_REGISTER_FENCED_ACTION_DECLARATION(__VA_ARGS__)                        \
    /**/

///////////////////////////////////////////////////////////////////////////////
/// \def HPX_REGISTER_ACTION_AND_FENCED(...)
/// \brief Register both an HPX action and its fenced action wrapper.
///
/// Convenience macro equivalent to invoking
/// \c HPX_REGISTER_ACTION(__VA_ARGS__) followed by
/// \c HPX_REGISTER_FENCED_ACTION(__VA_ARGS__).
#define HPX_REGISTER_ACTION_AND_FENCED(...)                                    \
    HPX_REGISTER_ACTION(__VA_ARGS__)                                           \
    HPX_REGISTER_FENCED_ACTION(__VA_ARGS__)                                    \
    /**/
