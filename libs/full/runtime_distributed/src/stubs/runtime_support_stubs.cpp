//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/performance_counters.hpp>

#include <hpx/runtime_distributed/applier.hpp>
#include <hpx/runtime_distributed/stubs/runtime_support.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <system_error>
#include <utility>

namespace hpx::components::stubs {

    namespace {

        template <typename Policy>
        auto disable_run_as_child(Policy&& p)
        {
            auto policy = p;
            auto hint = policy.get_hint();
            hint.runs_as_child_mode(hpx::threads::thread_execution_hint::none);
            policy.set_hint(hint);
            return policy;
        }

#if defined(HPX_HAVE_NETWORKING) && !defined(HPX_COMPUTE_DEVICE_CODE)
        // A distributed promise whose shared state is accessible to the
        // caller. With forced disconnects, the call is tracked in the shared
        // state so that a lost locality completes the future and the LCO is
        // kept alive for a late reply (see parcelset::detail::outstanding_call).
        class shutdown_promise : public hpx::distributed::promise<void>
        {
        public:
            auto get_shared_state() const
            {
                return this->shared_state_;
            }

#if defined(HPX_HAVE_FORCE_DISCONNECT)
            bool track(std::uint32_t const locality_id) const
            {
                return this->shared_state_->track(locality_id);
            }

            bool claim_completion() const
            {
                return this->shared_state_->claim_completion();
            }
#endif
        };
#endif
    }    // namespace

    hpx::future<int> runtime_support::load_components_async(
        [[maybe_unused]] hpx::id_type const& gid)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using action_type = server::runtime_support::load_components_action;
        return hpx::async<action_type>(
            disable_run_as_child(hpx::launch::async), gid);
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(0);
#endif
    }

    int runtime_support::load_components(hpx::id_type const& gid)
    {
        return load_components_async(gid).get();
    }

    hpx::future<void> runtime_support::call_startup_functions_async(
        [[maybe_unused]] hpx::id_type const& gid,
        [[maybe_unused]] bool pre_startup)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using action_type =
            server::runtime_support::call_startup_functions_action;

        return hpx::async<action_type>(
            disable_run_as_child(hpx::launch::async), gid, pre_startup);
#else
        HPX_ASSERT(false);
        return ::hpx::make_ready_future();
#endif
    }

    void runtime_support::call_startup_functions(
        hpx::id_type const& gid, bool pre_startup)
    {
        call_startup_functions_async(gid, pre_startup).get();
    }

    /// \brief Shutdown the given runtime system
    hpx::future<void> runtime_support::shutdown_async(
        [[maybe_unused]] hpx::id_type const& targetid,
        [[maybe_unused]] double timeout,
        [[maybe_unused]] bool const force_disconnect,
        [[maybe_unused]] double const notify_timeout)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        // Create a promise directly and execute the required action.
        // This action has implemented special response handling as the
        // back-parcel is sent explicitly (and synchronously).
        using action_type = server::runtime_support::shutdown_action;

#if defined(HPX_HAVE_NETWORKING)
        shutdown_promise value;
#else
        hpx::distributed::promise<void> value;
#endif
        auto f = value.get_future();

        // We need to make it unmanaged to avoid late refcnt requests
        id_type gid(
            value.get_id().get_gid(), id_type::management_type::unmanaged);

#if defined(HPX_HAVE_NETWORKING)
#if defined(HPX_HAVE_FORCE_DISCONNECT)
        // Track the call before the parcel is sent. If the target is about
        // to leave, the future is already completed with
        // locality_was_disconnected and the parcel must not be sent.
        if (std::uint32_t const target_locality =
                naming::get_locality_id_from_id(targetid);
            target_locality != agas::get_locality_id())
        {
            if (!value.track(target_locality))
            {
                return f;
            }
        }
#endif

        auto shared_state = value.get_shared_state();
        auto callback = [shared_state](std::error_code const& ec,
                            parcelset::parcel const& p) mutable {
            if (ec)
            {
                // as in parcelset::make_send_error: the parcel dump
                // goes into the auxinfo, not into the message that
                // the future's owner receives as what()
                std::exception_ptr const exception = hpx::detail::get_exception(
                    hpx::exception(ec), "runtime_support::shutdown_async",
                    __FILE__, __LINE__, parcelset::dump_parcel(p));
#if defined(HPX_HAVE_FORCE_DISCONNECT)
                // The target may have been removed already, completing the
                // call with locality_was_disconnected. Ignore the late error.
                if (!shared_state->claim_completion())
                {
                    return;
                }
#endif
                try
                {
                    shared_state->set_exception(exception);
                }
                catch (hpx::exception const& e)
                {
                    // The action may have answered already, ignore the late
                    // error.
                    if (e.get_error() != hpx::error::promise_already_satisfied)
                    {
                        throw;
                    }
                }
            }
        };

        try
        {
            hpx::post_cb<action_type>(targetid, HPX_MOVE(callback), timeout,
                HPX_MOVE(gid), force_disconnect, notify_timeout);
        }
        catch (...)
        {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
            if (!shared_state->claim_completion())
            {
                return f;
            }
#endif
            shared_state->set_exception(std::current_exception());
        }
#else
        hpx::post<action_type>(
            targetid, timeout, HPX_MOVE(gid), force_disconnect, notify_timeout);
#endif

        return f;
#else
        HPX_ASSERT(false);
        return ::hpx::make_ready_future();
#endif
    }

    void runtime_support::shutdown(hpx::id_type const& targetgid,
        double timeout, bool force_disconnect, double notify_timeout)
    {
        // The following get yields control while the action above
        // is executed and the result is returned to the future
        shutdown_async(targetgid, timeout, force_disconnect, notify_timeout)
            .get();
    }

    /// \brief Shutdown the runtime systems of all localities
    void runtime_support::shutdown_all(
        [[maybe_unused]] hpx::id_type const& targetgid,
        [[maybe_unused]] double timeout)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        hpx::post<server::runtime_support::shutdown_all_action>(
            targetgid, timeout, false);
#else
        HPX_ASSERT(false);
#endif
    }

    void runtime_support::shutdown_all([[maybe_unused]] double timeout)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        hpx::post<server::runtime_support::shutdown_all_action>(
            hpx::id_type(
                hpx::applier::get_applier().get_runtime_support_raw_gid(),
                hpx::id_type::management_type::unmanaged),
            timeout, false);
#else
        HPX_ASSERT(false);
#endif
    }

    ///////////////////////////////////////////////////////////////////////
    /// \brief Terminate the given runtime system
    hpx::future<void> runtime_support::terminate_async(
        [[maybe_unused]] hpx::id_type const& targetgid)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        // Create a future directly and execute the required action.
        // This action has implemented special response handling as the
        // back-parcel is sent explicitly (and synchronously).
        using action_type = server::runtime_support::terminate_action;

        hpx::distributed::promise<void> value;
        auto f = value.get_future();

        hpx::post<action_type>(targetgid, value.get_id());
        return f;
#else
        HPX_ASSERT(false);
        return ::hpx::make_ready_future();
#endif
    }

    void runtime_support::terminate(hpx::id_type const& targetgid)
    {
        // The following get yields control while the action above
        // is executed and the result is returned to the future
        terminate_async(targetgid).get();
    }

    /// \brief Terminate the runtime systems of all localities
    void runtime_support::terminate_all(
        [[maybe_unused]] hpx::id_type const& targetgid)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        hpx::post<server::runtime_support::terminate_all_action>(targetgid);
#else
        HPX_ASSERT(false);
#endif
    }

    void runtime_support::terminate_all()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        hpx::post<server::runtime_support::terminate_all_action>(hpx::id_type(
            hpx::applier::get_applier().get_runtime_support_raw_gid(),
            hpx::id_type::management_type::unmanaged));
#else
        HPX_ASSERT(false);
#endif
    }

    ///////////////////////////////////////////////////////////////////////
    void runtime_support::garbage_collect_non_blocking(
        [[maybe_unused]] hpx::id_type const& targetgid)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using action_type = server::runtime_support::garbage_collect_action;
        hpx::post<action_type>(targetgid);
#else
        HPX_ASSERT(false);
#endif
    }

    hpx::future<void> runtime_support::garbage_collect_async(
        [[maybe_unused]] hpx::id_type const& targetgid)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using action_type = server::runtime_support::garbage_collect_action;
        return hpx::async<action_type>(
            disable_run_as_child(hpx::launch::async), targetgid);
#else
        HPX_ASSERT(false);
        return ::hpx::make_ready_future();
#endif
    }

    void runtime_support::garbage_collect(
        [[maybe_unused]] hpx::id_type const& targetgid)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using action_type = server::runtime_support::garbage_collect_action;
        hpx::async<action_type>(
            disable_run_as_child(hpx::launch::async), targetgid)
            .get();
#else
        HPX_ASSERT(false);
#endif
    }

    ///////////////////////////////////////////////////////////////////////
    hpx::future<hpx::id_type> runtime_support::create_performance_counter_async(
        [[maybe_unused]] hpx::id_type const& targetgid,
        [[maybe_unused]] performance_counters::counter_info const& info)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        if (!naming::is_locality(targetgid))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "stubs::runtime_support::create_performance_counter_async",
                "The id passed as the first argument is not representing"
                " a locality");
        }

        using action_type =
            server::runtime_support::create_performance_counter_action;
        return hpx::async<action_type>(
            disable_run_as_child(hpx::launch::async), targetgid, info);
#else
        HPX_ASSERT(false);
        return ::hpx::make_ready_future(hpx::invalid_id);
#endif
    }

    hpx::id_type runtime_support::create_performance_counter(
        hpx::id_type const& targetgid,
        performance_counters::counter_info const& info, error_code& ec)
    {
        return create_performance_counter_async(targetgid, info).get(ec);
    }

    ///////////////////////////////////////////////////////////////////////
    /// \brief Retrieve configuration information
    hpx::future<util::section> runtime_support::get_config_async(
        [[maybe_unused]] hpx::id_type const& targetgid)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        // Create a future, execute the required action,
        // we simply return the initialized future, the caller needs
        // to call get() on the return value to obtain the result
        using action_type = server::runtime_support::get_config_action;
        return hpx::async<action_type>(
            disable_run_as_child(hpx::launch::async), targetgid);
#else
        HPX_ASSERT(false);
        return ::hpx::make_ready_future(util::section{});
#endif
    }

    void runtime_support::get_config(
        hpx::id_type const& targetgid, util::section& ini)
    {
        // The following get yields control while the action above
        // is executed and the result is returned to the future
        ini = get_config_async(targetgid).get();
    }

    ///////////////////////////////////////////////////////////////////////
    void runtime_support::remove_from_connection_cache_async(
        [[maybe_unused]] hpx::id_type const& target,
        [[maybe_unused]] naming::gid_type const& gid,
        [[maybe_unused]] parcelset::endpoints_type const& endpoints)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using action_type =
            server::runtime_support::remove_from_connection_cache_action;
        hpx::post<action_type>(target, gid, endpoints, false);
#else
        HPX_ASSERT(false);
#endif
    }
}    // namespace hpx::components::stubs
