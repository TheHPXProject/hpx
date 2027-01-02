//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/preprocessor.hpp>

#include <hpx/async_distributed/macros.hpp>

////////////////////////////////////////////////////////////////////////////////
// from async_colocated.hpp
#define HPX_DETAIL_REGISTER_COLOCATED_CONTINUATION_DECLARATION(Action, Name)   \
    HPX_UTIL_REGISTER_UNIQUE_FUNCTION_DECLARATION(                             \
        void(::hpx::id_type, ::hpx::id_type),                                  \
        (::hpx::util::functional::detail::async_continuation_impl<             \
            typename ::hpx::detail::async_colocated_bound_action<              \
                Action>::type,                                                 \
            ::hpx::util::unused_type>),                                        \
        Name)                                                                  \
    /**/

#define HPX_DETAIL_REGISTER_COLOCATED_CONTINUATION(Action, Name)               \
    HPX_UTIL_REGISTER_UNIQUE_FUNCTION(void(::hpx::id_type, ::hpx::id_type),    \
        (::hpx::util::functional::detail::async_continuation_impl<             \
            typename ::hpx::detail::async_colocated_bound_action<              \
                Action>::type,                                                 \
            ::hpx::util::unused_type>),                                        \
        Name)                                                                  \
    /**/

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
#define HPX_DETAIL_REGISTER_PINNED_COLOCATED_DECLARATION(Action, Name)         \
    HPX_REGISTER_ACTION_DECLARATION(                                           \
        ::hpx::detail::pinned_colocated_action<Action>,                        \
        HPX_PP_CAT(pinned_action_, Name))                                      \
    HPX_UTIL_REGISTER_UNIQUE_FUNCTION_DECLARATION(void(::hpx::id_type),        \
        (::hpx::detail::pinned_forward_success<Action>),                       \
        HPX_PP_CAT(pinned_forward_, Name))                                     \
    HPX_UTIL_REGISTER_UNIQUE_FUNCTION_DECLARATION(                             \
        void(::hpx::id_type, ::hpx::id_type),                                  \
        (::hpx::detail::pinned_colocated_continuation<Action,                  \
            ::hpx::util::unused_type>),                                        \
        HPX_PP_CAT(pinned_continuation_, Name))                                \
    HPX_UTIL_REGISTER_UNIQUE_FUNCTION_DECLARATION(                             \
        typename ::hpx::detail::pinned_colocated_reply<Action>::signature,     \
        (::hpx::detail::pinned_colocated_reply<Action>),                       \
        HPX_PP_CAT(pinned_reply_, Name))                                       \
    /**/
#define HPX_DETAIL_REGISTER_PINNED_COLOCATED(Action, Name)                     \
    HPX_REGISTER_ACTION(::hpx::detail::pinned_colocated_action<Action>,        \
        HPX_PP_CAT(pinned_action_, Name))                                      \
    HPX_UTIL_REGISTER_UNIQUE_FUNCTION(void(::hpx::id_type),                    \
        (::hpx::detail::pinned_forward_success<Action>),                       \
        HPX_PP_CAT(pinned_forward_, Name))                                     \
    HPX_UTIL_REGISTER_UNIQUE_FUNCTION(void(::hpx::id_type, ::hpx::id_type),    \
        (::hpx::detail::pinned_colocated_continuation<Action,                  \
            ::hpx::util::unused_type>),                                        \
        HPX_PP_CAT(pinned_continuation_, Name))                                \
    HPX_UTIL_REGISTER_UNIQUE_FUNCTION(                                         \
        typename ::hpx::detail::pinned_colocated_reply<Action>::signature,     \
        (::hpx::detail::pinned_colocated_reply<Action>),                       \
        HPX_PP_CAT(pinned_reply_, Name))                                       \
    /**/
#else
#define HPX_DETAIL_REGISTER_PINNED_COLOCATED_DECLARATION(Action, Name)
#define HPX_DETAIL_REGISTER_PINNED_COLOCATED(Action, Name)
#endif

#define HPX_REGISTER_ASYNC_COLOCATED_DECLARATION(Action, Name)                 \
    HPX_DETAIL_REGISTER_COLOCATED_CONTINUATION_DECLARATION(Action, Name)       \
    HPX_DETAIL_REGISTER_PINNED_COLOCATED_DECLARATION(Action, Name)             \
    /**/
#define HPX_REGISTER_ASYNC_COLOCATED(Action, Name)                             \
    HPX_DETAIL_REGISTER_COLOCATED_CONTINUATION(Action, Name)                   \
    HPX_DETAIL_REGISTER_PINNED_COLOCATED(Action, Name)                         \
    /**/

////////////////////////////////////////////////////////////////////////////////
// from register_post_colocated.hpp
#define HPX_REGISTER_APPLY_COLOCATED_DECLARATION(Action, Name)
#define HPX_REGISTER_APPLY_COLOCATED(action, name)
