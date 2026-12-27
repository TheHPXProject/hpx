//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/async_distributed/base_lco.hpp>
#include <hpx/async_distributed/detail/locality_disconnected.hpp>
#include <hpx/async_distributed/post.hpp>
#include <hpx/async_distributed/trigger_lco.hpp>
#if defined(HPX_MSVC) && !defined(HPX_DEBUG)
#include <hpx/async_distributed/base_lco_with_value.hpp>
#endif

#include <exception>
#include <system_error>
#include <utility>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx {

    void trigger_lco_event([[maybe_unused]] hpx::id_type id,
        [[maybe_unused]] naming::address&& addr,
        [[maybe_unused]] bool move_credits)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using set_action = lcos::base_lco::set_event_action;

        constexpr launch::async_policy policy(
            actions::action_priority<set_action>(),
            actions::action_stacksize<set_action>());
        if (move_credits &&
            id.get_management_type() !=
                hpx::id_type::management_type::unmanaged)
        {
            hpx::id_type const target(
                id.get_gid(), id_type::management_type::managed_move_credit);
            id.make_unmanaged();

            detail::post_impl<set_action>(target, HPX_MOVE(addr), policy);
        }
        else
        {
            detail::post_impl<set_action>(id, HPX_MOVE(addr), policy);
        }
#else
        HPX_ASSERT(false);
#endif
    }

    void trigger_lco_event([[maybe_unused]] hpx::id_type id,
        [[maybe_unused]] naming::address&& addr,
        [[maybe_unused]] hpx::id_type const& cont,
        [[maybe_unused]] bool move_credits)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using set_action = lcos::base_lco::set_event_action;
        using local_result_type =
            hpx::traits::extract_action<set_action>::local_result_type;
        using remote_result_type =
            hpx::traits::extract_action<set_action>::remote_result_type;

        constexpr launch::async_policy policy(
            actions::action_priority<set_action>(),
            actions::action_stacksize<set_action>());
        if (move_credits &&
            id.get_management_type() !=
                hpx::id_type::management_type::unmanaged)
        {
            hpx::id_type const target(
                id.get_gid(), id_type::management_type::managed_move_credit);
            id.make_unmanaged();

            detail::post_impl<set_action>(
                actions::typed_continuation<local_result_type,
                    remote_result_type>(cont),
                target, HPX_MOVE(addr), policy);
        }
        else
        {
            detail::post_impl<set_action>(
                actions::typed_continuation<local_result_type,
                    remote_result_type>(cont),
                id, HPX_MOVE(addr), policy);
        }
#else
        HPX_ASSERT(false);
#endif
    }

#if defined(HPX_HAVE_NETWORKING)
    void detail::set_lco_value_handler::operator()(
        std::error_code const& ec, parcelset::parcel const& p) const
    {
        // A destination that went away can't be told: the caller notices the
        // loss of the locality on its own (see packaged_action). Any other
        // error means the value didn't reach the LCO: the preprocessing and
        // the serialization fail before anything is written. Only a transport
        // error reported after the parcel was written completely could be
        // wrong, the LCO would then get the error after the value.
        if (!ec || parcelset::is_locality_lost_error(ec) ||
            hpx::detail::locality_is_disconnected(lco))
        {
            return;
        }

        // This may run on a thread of the parcelport, or inside the send
        // that failed: sending the error (it may wait for AGAS) happens on a
        // thread of its own, as in parcelhandler::invoke_if_not_default_handler.
        // It goes out without a handler: if it can't be sent either, the
        // parcel layer reports it. Nothing may leave here.
        hpx::detail::try_catch_exception_ptr(
            [&] {
                std::exception_ptr e = HPX_GET_EXCEPTION(
                    ec, "hpx::set_lco_value", parcelset::dump_parcel(p));

                // a thread made while the runtime stops may never run
                if (hpx::is_stopped() ||
                    !hpx::threads::threadmanager_is(hpx::state::running))
                {
                    parcelset::detail::report_and_log_error(e, [&] {
                        return hpx::util::format(
                            "hpx::set_lco_value: sending a value failed, and "
                            "the runtime is stopping: {}",
                            ec.message());
                    });
                    return;
                }

                hpx::post([lco = lco, e = HPX_MOVE(e)] {
                    hpx::detail::try_catch_exception_ptr(
                        [&] { set_lco_error(lco, e, false); },
                        [&](std::exception_ptr const& ep) {
                            parcelset::detail::report_and_log_error(ep, [&] {
                                return hpx::util::format(
                                    "hpx::set_lco_value: passing the error "
                                    "of a failed send to the LCO failed: {}",
                                    hpx::get_error_what(ep));
                            });
                        });
                });
            },
            [&](std::exception_ptr const& ep) {
                // no thread could be made (the runtime is stopping)
                parcelset::detail::report_and_log_error(ep, [&] {
                    return hpx::util::format(
                        "hpx::set_lco_value: sending a value failed ({}), and "
                        "passing the error to the LCO failed: {}",
                        ec.message(), hpx::get_error_what(ep));
                });
            });
    }
#endif

    void set_lco_error([[maybe_unused]] hpx::id_type id,
        [[maybe_unused]] naming::address&& addr,
        [[maybe_unused]] std::exception_ptr const& e,
        [[maybe_unused]] bool move_credits)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using set_action = lcos::base_lco::set_exception_action;

        constexpr launch::async_policy policy(
            actions::action_priority<set_action>(),
            actions::action_stacksize<set_action>());
        if (move_credits &&
            id.get_management_type() !=
                hpx::id_type::management_type::unmanaged)
        {
            hpx::id_type const target(
                id.get_gid(), id_type::management_type::managed_move_credit);
            id.make_unmanaged();

            detail::post_impl<set_action>(target, HPX_MOVE(addr), policy, e);
        }
        else
        {
            detail::post_impl<set_action>(id, HPX_MOVE(addr), policy, e);
        }
#else
        HPX_ASSERT(false);
#endif
    }

    void set_lco_error([[maybe_unused]] hpx::id_type id,
        [[maybe_unused]] naming::address&& addr,
        [[maybe_unused]] std::exception_ptr&& e,
        [[maybe_unused]] bool const move_credits)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using set_action = lcos::base_lco::set_exception_action;

        constexpr launch::async_policy policy(
            actions::action_priority<set_action>(),
            actions::action_stacksize<set_action>());
        if (move_credits &&
            id.get_management_type() !=
                hpx::id_type::management_type::unmanaged)
        {
            hpx::id_type const target(
                id.get_gid(), id_type::management_type::managed_move_credit);
            id.make_unmanaged();

            detail::post_impl<set_action>(
                target, HPX_MOVE(addr), policy, HPX_MOVE(e));
        }
        else
        {
            detail::post_impl<set_action>(
                id, HPX_MOVE(addr), policy, HPX_MOVE(e));
        }
#else
        HPX_ASSERT(false);
#endif
    }

    void set_lco_error([[maybe_unused]] hpx::id_type id,
        [[maybe_unused]] naming::address&& addr,
        [[maybe_unused]] std::exception_ptr const& e,
        [[maybe_unused]] hpx::id_type const& cont,
        [[maybe_unused]] bool const move_credits)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using set_action = lcos::base_lco::set_exception_action;
        using local_result_type =
            hpx::traits::extract_action<set_action>::local_result_type;
        using remote_result_type =
            hpx::traits::extract_action<set_action>::remote_result_type;

        constexpr launch::async_policy policy(
            actions::action_priority<set_action>(),
            actions::action_stacksize<set_action>());
        if (move_credits &&
            id.get_management_type() !=
                hpx::id_type::management_type::unmanaged)
        {
            hpx::id_type const target(
                id.get_gid(), id_type::management_type::managed_move_credit);
            id.make_unmanaged();

            detail::post_impl<set_action>(
                actions::typed_continuation<local_result_type,
                    remote_result_type>(cont),
                target, HPX_MOVE(addr), policy, e);
        }
        else
        {
            detail::post_impl<set_action>(
                actions::typed_continuation<local_result_type,
                    remote_result_type>(cont),
                id, HPX_MOVE(addr), policy, e);
        }
#else
        HPX_ASSERT(false);
#endif
    }

    void set_lco_error([[maybe_unused]] hpx::id_type id,
        [[maybe_unused]] naming::address&& addr,
        [[maybe_unused]] std::exception_ptr&& e,
        [[maybe_unused]] hpx::id_type const& cont,
        [[maybe_unused]] bool move_credits)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using set_action = lcos::base_lco::set_exception_action;
        using local_result_type =
            hpx::traits::extract_action<set_action>::local_result_type;
        using remote_result_type =
            hpx::traits::extract_action<set_action>::remote_result_type;

        constexpr launch::async_policy policy(
            actions::action_priority<set_action>(),
            actions::action_stacksize<set_action>());
        if (move_credits &&
            id.get_management_type() !=
                hpx::id_type::management_type::unmanaged)
        {
            hpx::id_type const target(
                id.get_gid(), id_type::management_type::managed_move_credit);
            id.make_unmanaged();

            detail::post_impl<set_action>(
                actions::typed_continuation<local_result_type,
                    remote_result_type>(cont),
                target, HPX_MOVE(addr), policy, HPX_MOVE(e));
        }
        else
        {
            detail::post_impl<set_action>(
                actions::typed_continuation<local_result_type,
                    remote_result_type>(cont),
                id, HPX_MOVE(addr), policy, HPX_MOVE(e));
        }
#else
        HPX_ASSERT(false);
#endif
    }

#if defined(HPX_MSVC) && !defined(HPX_DEBUG)
    ///////////////////////////////////////////////////////////////////////////
    // Explicitly instantiate specific post needed for set_lco_value for MSVC
    // (in release mode only, leads to missing symbols otherwise).
    template bool post<lcos::base_lco_with_value<util::unused_type,
                           util::unused_type>::set_value_action,
        util::unused_type>(hpx::id_type const&, util::unused_type&&);
#endif
}    // namespace hpx
