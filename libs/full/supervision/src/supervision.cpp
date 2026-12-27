//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/supervision/server/activity_agent.hpp>
#include <hpx/supervision/server/agent.hpp>
#include <hpx/supervision/server/running_callback.hpp>
#include <hpx/supervision/server/supervision_manager.hpp>
#include <hpx/supervision/supervision_api.hpp>
#include <hpx/supervision/supervision_manager.hpp>

#include <hpx/config/warnings_prefix.hpp>

using hpx::supervision::server::supervision_manager;

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>

HPX_DEFINE_COMPONENT_NAME(supervision_manager, hpx_supervision_manager)
HPX_DEFINE_GET_COMPONENT_TYPE_STATIC(supervision_manager,
    to_int(components::component_enum_type::supervision_manager))

HPX_REGISTER_ACTION_ID(
    hpx::supervision::server::supervision_manager::publish_event_action,
    supervision_manager_publish_event_action,
    hpx::actions::supervision_manager_publish_event_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::supervision::server::supervision_manager::register_observer_action,
    supervision_manager_register_observer_action,
    hpx::actions::supervision_manager_register_observer_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::supervision::server::supervision_manager::unregister_observer_action,
    supervision_manager_unregister_observer_action,
    hpx::actions::supervision_manager_unregister_observer_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::supervision::server::supervision_manager::query_state_action,
    supervision_manager_query_state_action,
    hpx::actions::supervision_manager_query_state_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::supervision::server::supervision_manager::await_terminal_action,
    supervision_manager_await_terminal_action,
    hpx::actions::supervision_manager_await_terminal_action_id)
HPX_REGISTER_ACTION_ID(hpx::supervision::server::supervision_manager::
                           register_activity_observer_action,
    supervision_register_activity_observer__action,
    hpx::actions::supervision_manager_register_activity_observer_action_id)
HPX_REGISTER_ACTION_ID(hpx::supervision::server::supervision_manager::
                           unregister_activity_observer_action,
    supervision_manager_unregister_activity_observer_action,
    hpx::actions::supervision_manager_unregister_activity_observer_action_id)
HPX_REGISTER_ACTION_ID(
    hpx::supervision::server::supervision_manager::remove_target_action,
    supervision_manager_remove_target_action,
    hpx::actions::supervision_manager_remove_target_action_id)

namespace hpx::supervision {

    ///////////////////////////////////////////////////////////////////////////
    bool is_valid_transition(event const from, event const to) noexcept
    {
        switch (from)
        {
        case event::unknown:
            // the first event recorded for a target must be `started`
            return to == event::started;

        case event::started:
            return to == event::started || to == event::running ||
                to == event::failed || to == event::losing_locality;

        case event::running:
            return to == event::running || to == event::suspending ||
                to == event::completed || to == event::failed ||
                to == event::losing_locality;

        case event::suspending:
            return to == event::suspending || to == event::running ||
                to == event::completed || to == event::failed ||
                to == event::losing_locality;

        case event::losing_locality:
            // a locality that is going away can only end in failure
            return to == event::failed;

        case event::completed:
        case event::failed:
            // terminal states, no outgoing transitions
            return false;
        }
        return false;
    }

    namespace {

        template <typename Result, typename Action, typename LocalOp,
            typename... Args>
        hpx::future<Result> supervision_dispatch(
            hpx::id_type const& locality, LocalOp&& local_op, Args&&... args)
        {
            // handle local requests locally
            if (locality.get_gid() == agas::get_locality())
            {
                return hpx::detail::try_catch_exception_ptr(
                    HPX_FORWARD(LocalOp, local_op),
                    [&](std::exception_ptr const& ep) {
                        return hpx::make_exceptional_future<Result>(ep);
                    });
            }

            auto dest = hpx::id_type(
                supervision_manager::get_service_instance(locality),
                hpx::id_type::management_type::unmanaged);
            return hpx::async(Action(), dest, HPX_FORWARD(Args, args)...);
        }

        // A remote manager only removes an unregistered observer. Drain it
        // once that has succeeded: a rejected request finishes no delivery.
        // The delivery the calling thread runs for the observer, if any, is
        // not waited for. DeactivateAndWait is the observer agent's
        // deactivate_and_wait_action.
        template <typename DeactivateAndWait>
        hpx::future<void> drain_after_remote_unregister(
            hpx::future<void>&& unregistered,
            hpx::id_type const& observer_handle)
        {
            std::uint64_t const own_delivery =
                server::detail::running_delivery(observer_handle);
            return hpx::future<void>(unregistered.then(hpx::launch::sync,
                [own_delivery, observer_handle](hpx::future<void>&& f) {
                    f.get();
                    return server::detail::drain_unregistered<
                        DeactivateAndWait>(own_delivery, observer_handle);
                }));
        }
    }    // namespace

    ///////////////////////////////////////////////////////////////////////////
    // Publish a lifecycle event from within an actor or action
    namespace {

        hpx::future<publish_result> publish_event_helper(
            hpx::id_type const& locality, hpx::id_type const& target,
            hpx::supervision::event const ev, std::uint64_t epoch)
        {
            using action_type =
                server::supervision_manager::publish_event_action;
            return supervision_dispatch<publish_result, action_type>(
                locality,
                [&]() {
                    return hpx::make_ready_future<publish_result>(
                        get_supervision_manager().publish_event(
                            target, ev, epoch));
                },
                target, ev, epoch);
        }
    }    // namespace

    hpx::future<publish_result> publish_event(hpx::id_type const& locality,
        hpx::id_type const& target, hpx::supervision::event const ev,
        std::uint64_t const epoch)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::publish_event",
                "The id passed as the first argument is not representing "
                "a locality");
        }
        if (!target)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::publish_event",
                "The id passed as the second argument is not representing "
                "a valid target");
        }

        return publish_event_helper(locality, target, ev, epoch);
    }

    publish_result publish_event(hpx::launch::sync_policy,
        hpx::id_type const& locality, hpx::id_type const& target,
        hpx::supervision::event const ev, std::uint64_t const epoch,
        hpx::error_code& ec)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::publish_event",
                "The id passed as the first argument is not representing "
                "a locality");
            return publish_result::already_terminal;
        }
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::publish_event",
                "The id passed as the second argument is not representing "
                "a valid target");
            return publish_result::already_terminal;
        }

        return publish_event_helper(locality, target, ev, epoch).get(ec);
    }

    // purely local request
    publish_result publish_event(hpx::id_type const& target,
        hpx::supervision::event const ev, std::uint64_t const epoch,
        hpx::error_code& ec)
    {
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::publish_event",
                "The id passed as the first argument is not representing "
                "a valid target");
            return publish_result::already_terminal;
        }

        return get_supervision_manager().publish_event(target, ev, epoch, ec);
    }

    // purely local request, never notifies observers
    publish_result publish_event_no_notify(hpx::id_type const& target,
        hpx::supervision::event const ev, std::uint64_t const epoch,
        hpx::error_code& ec)
    {
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::publish_event_no_notify",
                "The id passed as the first argument is not representing "
                "a valid target");
            return publish_result::already_terminal;
        }

        return get_supervision_manager().publish_event_no_notify(
            target, ev, epoch, ec);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Completion Query
    void serialize(hpx::serialization::output_archive& ar,
        lifecycle_state const& state, unsigned int)
    {
        ar << state.actor << state.last_event << state.timestamp
           << state.event_sequence_number << state.epoch << state.ec;
    }

    void serialize(hpx::serialization::input_archive& ar,
        lifecycle_state& state, unsigned int)
    {
        ar >> state.actor >> state.last_event >> state.timestamp >>
            state.event_sequence_number >> state.epoch >> state.ec;
    }

    namespace {

        hpx::future<lifecycle_state> query_state_helper(
            hpx::id_type const& locality, hpx::id_type const& target)
        {
            using action_type = server::supervision_manager::query_state_action;
            return supervision_dispatch<lifecycle_state, action_type>(
                locality,
                [&]() {
                    return hpx::make_ready_future<lifecycle_state>(
                        get_supervision_manager().query_state(target));
                },
                target);
        }
    }    // namespace

    hpx::future<lifecycle_state> query_state(
        hpx::id_type const& locality, hpx::id_type const& target)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::query_state",
                "The id passed as the first argument is not representing "
                "a locality");
        }
        if (!target)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::query_state",
                "The id passed as the second argument is not representing "
                "a valid target");
        }

        return query_state_helper(locality, target);
    }

    lifecycle_state query_state(hpx::launch::sync_policy,
        hpx::id_type const& locality, hpx::id_type const& target,
        hpx::error_code& ec)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::query_state",
                "The id passed as the first argument is not representing "
                "a locality");
            return {};
        }
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::query_state",
                "The id passed as the second argument is not representing "
                "a valid target");
            return {};
        }

        return query_state_helper(locality, target).get(ec);
    }

    lifecycle_state query_state(hpx::id_type const& target, hpx::error_code& ec)
    {
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::query_state",
                "The id passed as the first argument is not representing "
                "a valid target");
            return {};
        }

        return get_supervision_manager().query_state(target, ec);
    }

    /////////////////////////////////////////////////////////////////////////////
    void serialize(hpx::serialization::output_archive& ar,
        lifecycle_event_notification const& notification, unsigned int)
    {
        ar << notification.actor << notification.event
           << notification.event_time << notification.event_sequence_number
           << notification.epoch << notification.ec;
    }

    void serialize(hpx::serialization::input_archive& ar,
        lifecycle_event_notification& notification, unsigned int)
    {
        ar >> notification.actor >> notification.event >>
            notification.event_time >> notification.event_sequence_number >>
            notification.epoch >> notification.ec;
    }

    // Register a callback to observe lifecycle events from a target actor
    namespace {

        hpx::future<hpx::id_type> register_observer_helper(
            hpx::id_type const& locality, hpx::id_type const& target,
            lifecycle_callback const& callback,
            std::uint64_t const epoch_filter)
        {
            auto agent = server::create_agent(callback);

            using action_type =
                server::supervision_manager::register_observer_action;
            return supervision_dispatch<hpx::id_type, action_type>(
                locality,
                [&]() {
                    return hpx::make_ready_future<hpx::id_type>(
                        get_supervision_manager().register_observer(
                            target, agent, epoch_filter));
                },
                target, agent, epoch_filter);
        }
    }    // namespace

    hpx::future<hpx::id_type> register_observer(hpx::id_type const& locality,
        hpx::id_type const& target, lifecycle_callback const& callback,
        std::optional<std::uint64_t> const epoch_filter)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::register_observer",
                "The id passed as the first argument is not representing "
                "a locality");
        }
        if (!target)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::register_observer",
                "The id passed as the second argument is not representing "
                "a valid target");
        }

        return register_observer_helper(locality, target, callback,
            epoch_filter.value_or(static_cast<std::uint64_t>(-1)));
    }

    hpx::id_type register_observer(hpx::launch::sync_policy,
        hpx::id_type const& locality, hpx::id_type const& target,
        lifecycle_callback const& callback,
        std::optional<std::uint64_t> const epoch_filter, hpx::error_code& ec)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::register_observer",
                "The id passed as the first argument is not representing "
                "a locality");
            return hpx::invalid_id;
        }
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::register_observer",
                "The id passed as the second argument is not representing "
                "a valid target");
            return hpx::invalid_id;
        }

        return register_observer_helper(locality, target, callback,
            epoch_filter.value_or(static_cast<std::uint64_t>(-1)))
            .get(ec);
    }

    hpx::id_type register_observer(hpx::id_type const& target,
        lifecycle_callback const& callback,
        std::optional<std::uint64_t> const epoch_filter, hpx::error_code& ec)
    {
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::register_observer",
                "The id passed as the first argument is not representing "
                "a valid target");
            return hpx::invalid_id;
        }

        auto agent = server::create_agent(callback);
        return get_supervision_manager().register_observer(target,
            HPX_MOVE(agent),
            epoch_filter.value_or(static_cast<std::uint64_t>(-1)), ec);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Unregister a callback
    namespace {

        hpx::future<void> unregister_observer_helper(
            hpx::id_type const& locality, hpx::id_type const& observer_handle)
        {
            using action_type =
                server::supervision_manager::unregister_observer_action;

            hpx::future<void> unregistered =
                supervision_dispatch<void, action_type>(
                    locality,
                    [&]() {
                        get_supervision_manager().unregister_observer(
                            observer_handle);
                        return hpx::make_ready_future();
                    },
                    observer_handle);

            // the local manager has drained the observer already
            if (locality.get_gid() == agas::get_locality())
            {
                return unregistered;
            }

            return drain_after_remote_unregister<
                server::agent_component::deactivate_and_wait_action>(
                HPX_MOVE(unregistered), observer_handle);
        }
    }    // namespace

    hpx::future<void> unregister_observer(
        hpx::id_type const& locality, hpx::id_type const& observer_handle)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::unregister_observer",
                "The id passed as the first argument is not representing "
                "a locality");
        }
        if (!observer_handle)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::unregister_observer",
                "The id passed as the second argument is not representing "
                "a valid observer handle");
        }

        return unregister_observer_helper(locality, observer_handle);
    }

    void unregister_observer(hpx::launch::sync_policy,
        hpx::id_type const& locality, hpx::id_type const& observer_handle,
        hpx::error_code& ec)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::unregister_observer",
                "The id passed as the first argument is not representing "
                "a locality");
            return;
        }
        if (!observer_handle)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::unregister_observer",
                "The id passed as the second argument is not representing "
                "a valid observer handle");
            return;
        }

        unregister_observer_helper(locality, observer_handle).get(ec);
    }

    // Local callback unregistration
    void unregister_observer(
        hpx::id_type const& observer_handle, hpx::error_code& ec)
    {
        if (!observer_handle)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::unregister_observer",
                "The id passed as the first argument is not representing "
                "a valid observer handle");
            return;
        }

        get_supervision_manager().unregister_observer(observer_handle, ec);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Clear all locally tracked state for a target
    namespace {

        hpx::future<void> remove_target_helper(
            hpx::id_type const& locality, hpx::id_type const& target)
        {
            using action_type =
                server::supervision_manager::remove_target_action;
            return supervision_dispatch<void, action_type>(
                locality,
                [&]() {
                    get_supervision_manager().remove_target(target);
                    return hpx::make_ready_future();
                },
                target);
        }
    }    // namespace

    hpx::future<void> remove_target(
        hpx::id_type const& locality, hpx::id_type const& target)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::remove_target",
                "The id passed as the first argument is not representing "
                "a locality");
        }
        if (!target)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::remove_target",
                "The id passed as the second argument is not representing "
                "a valid target");
        }

        return remove_target_helper(locality, target);
    }

    void remove_target(hpx::launch::sync_policy, hpx::id_type const& locality,
        hpx::id_type const& target, hpx::error_code& ec)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::remove_target",
                "The id passed as the first argument is not representing "
                "a locality");
            return;
        }
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::remove_target",
                "The id passed as the second argument is not representing "
                "a valid target");
            return;
        }

        remove_target_helper(locality, target).get(ec);
    }

    // Local target-state removal
    void remove_target(hpx::id_type const& target, hpx::error_code& ec)
    {
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::remove_target",
                "The id passed as the first argument is not representing "
                "a valid target");
            return;
        }

        get_supervision_manager().remove_target(target, ec);
    }

    ////////////////////////////////////////////////////////////////////////////
    // Wait for the target to reach a terminal state
    namespace {

        hpx::future<lifecycle_state> await_terminal_helper(
            hpx::id_type const& locality, hpx::id_type const& target,
            std::uint64_t epoch, std::chrono::steady_clock::duration timeout)
        {
            using action_type =
                server::supervision_manager::await_terminal_action;
            return supervision_dispatch<lifecycle_state, action_type>(
                locality,
                [&]() {
                    return get_supervision_manager().await_terminal(
                        target, epoch, timeout);
                },
                target, epoch, timeout);
        }
    }    // namespace

    hpx::future<lifecycle_state> await_terminal(hpx::id_type const& locality,
        hpx::id_type const& target, std::uint64_t const epoch,
        std::optional<std::chrono::steady_clock::duration> const timeout)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::await_terminal",
                "The id passed as the first argument is not representing "
                "a locality");
        }
        if (!target)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::await_terminal",
                "The id passed as the second argument is not representing "
                "a valid target");
        }

        return await_terminal_helper(locality, target, epoch,
            timeout.value_or((std::chrono::steady_clock::duration::max) ()));
    }

    lifecycle_state await_terminal(hpx::launch::sync_policy,
        hpx::id_type const& locality, hpx::id_type const& target,
        std::uint64_t const epoch,
        std::optional<std::chrono::steady_clock::duration> const timeout,
        hpx::error_code& ec)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::await_terminal",
                "The id passed as the first argument is not representing "
                "a locality");
            return {};
        }
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::await_terminal",
                "The id passed as the second argument is not representing "
                "a valid target");
            return {};
        }

        return await_terminal_helper(locality, target, epoch,
            timeout.value_or((std::chrono::steady_clock::duration::max) ()))
            .get(ec);
    }

    hpx::future<lifecycle_state> await_terminal(hpx::id_type const& target,
        std::uint64_t const epoch,
        std::optional<std::chrono::steady_clock::duration> const timeout)
    {
        if (!target)
        {
            return hpx::make_exceptional_future<lifecycle_state>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::supervision::await_terminal",
                    "The id passed as the first argument is not representing "
                    "a valid target"));
        }

        return get_supervision_manager().await_terminal(target, epoch,
            timeout.value_or((std::chrono::steady_clock::duration::max) ()));
    }

    lifecycle_state await_terminal(hpx::launch::sync_policy,
        hpx::id_type const& target, std::uint64_t const epoch,
        std::optional<std::chrono::steady_clock::duration> const timeout,
        hpx::error_code& ec)
    {
        if (!target)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::await_terminal",
                "The id passed as the first argument is not representing "
                "a valid target");
            return {};
        }

        return get_supervision_manager()
            .await_terminal(target, epoch,
                timeout.value_or((std::chrono::steady_clock::duration::max) ()))
            .get(ec);
    }

    ///////////////////////////////////////////////////////////////////////////
    namespace {

        // The failure-detection timeout set on this locality with
        // set_failure_detection_timeout() in milliseconds, or 0 if none was
        // set. Only the value itself is shared, it orders nothing else:
        // relaxed suffices.
        std::atomic<std::int64_t> set_failure_detection_timeout_ms{0};

        // The timeout the configuration of the current runtime sets, or the
        // default if there is no runtime (yet) or the setting isn't a
        // positive number. Not cached: a value read before the runtime
        // started, or from an earlier runtime, must not stick.
        std::int64_t configured_failure_detection_timeout() noexcept
        {
            std::int64_t const dflt = default_failure_detection_timeout.count();
            try
            {
                std::int64_t const ms = hpx::util::from_string<std::int64_t>(
                    hpx::get_config_entry(
                        "hpx.supervision.failure_detection_timeout",
                        std::to_string(dflt)),
                    dflt);
                return ms > 0 ? ms : dflt;
            }
            catch (...)
            {
                // no runtime configuration (yet), or none that can be read
                return dflt;
            }
        }
    }    // namespace

    std::chrono::milliseconds get_failure_detection_timeout() noexcept
    {
        // a timeout set explicitly takes precedence over the configuration
        std::int64_t ms =
            set_failure_detection_timeout_ms.load(std::memory_order_relaxed);
        if (ms <= 0)
        {
            ms = configured_failure_detection_timeout();
        }

        // Bounded, so that the deadlines computed from it (in the steady
        // clock's units, which may be nanoseconds) can't overflow, wherever
        // the timeout is used.
        return (std::min) (std::chrono::milliseconds(ms),
            max_failure_detection_timeout);
    }

    void set_failure_detection_timeout(
        std::chrono::milliseconds const timeout) noexcept
    {
        if (timeout.count() > 0)
        {
            set_failure_detection_timeout_ms.store(
                timeout.count(), std::memory_order_relaxed);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    dispatch_outcome check_admission(
        hpx::id_type const& target, std::uint64_t const epoch)
    {
        if (!target)
        {
            // nothing is latched against an invalid target
            return dispatch_outcome::admitted;
        }

        return get_supervision_manager().check_admission(target, epoch);
    }

    ///////////////////////////////////////////////////////////////////////////
    void serialize(hpx::serialization::output_archive& ar,
        activity_notification const& notification, unsigned int)
    {
        ar << notification.actor << notification.state
           << notification.transition << notification.event_time
           << notification.epoch << notification.ec;
    }

    void serialize(hpx::serialization::input_archive& ar,
        activity_notification& notification, unsigned int)
    {
        ar >> notification.actor >> notification.state >>
            notification.transition >> notification.event_time >>
            notification.epoch >> notification.ec;
    }

    // Register a callback to observe activity-state transitions of all
    // targets tracked by a locality's supervision manager
    namespace {

        hpx::future<hpx::id_type> register_activity_observer_helper(
            hpx::id_type const& locality, hpx::id_type const& agent,
            std::uint64_t const epoch_filter)
        {
            using action_type =
                server::supervision_manager::register_activity_observer_action;
            return supervision_dispatch<hpx::id_type, action_type>(
                locality,
                [&]() {
                    return hpx::make_ready_future<hpx::id_type>(
                        get_supervision_manager().register_activity_observer(
                            agent, epoch_filter));
                },
                agent, epoch_filter);
        }
    }    // namespace

    hpx::future<hpx::id_type> register_activity_observer(
        hpx::id_type const& locality, activity_callback const& callback,
        std::optional<std::uint64_t> const epoch_filter)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::register_activity_observer",
                "The id passed as the first argument is not representing "
                "a locality");
        }

        auto const agent = server::create_activity_agent(callback);
        return register_activity_observer_helper(locality, agent,
            epoch_filter.value_or(static_cast<std::uint64_t>(-1)));
    }

    hpx::id_type register_activity_observer(hpx::launch::sync_policy,
        hpx::id_type const& locality, activity_callback const& callback,
        std::optional<std::uint64_t> const epoch_filter, hpx::error_code& ec)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::register_activity_observer",
                "The id passed as the first argument is not representing "
                "a locality");
            return hpx::invalid_id;
        }

        auto const agent = server::create_activity_agent(callback);
        return register_activity_observer_helper(locality, agent,
            epoch_filter.value_or(static_cast<std::uint64_t>(-1)))
            .get(ec);
    }

    hpx::id_type register_activity_observer(activity_callback const& callback,
        std::optional<std::uint64_t> const epoch_filter, hpx::error_code& ec)
    {
        auto const agent = server::create_activity_agent(callback);
        return get_supervision_manager().register_activity_observer(
            agent, epoch_filter.value_or(static_cast<std::uint64_t>(-1)), ec);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Unregister a previously registered activity observer
    namespace {

        hpx::future<void> unregister_activity_observer_helper(
            hpx::id_type const& locality, hpx::id_type const& observer_handle)
        {
            using action_type = server::supervision_manager::
                unregister_activity_observer_action;

            hpx::future<void> unregistered =
                supervision_dispatch<void, action_type>(
                    locality,
                    [&]() {
                        get_supervision_manager().unregister_activity_observer(
                            observer_handle);
                        return hpx::make_ready_future();
                    },
                    observer_handle);

            // the local manager has drained the observer already
            if (locality.get_gid() == agas::get_locality())
            {
                return unregistered;
            }

            return drain_after_remote_unregister<
                server::activity_agent_component::deactivate_and_wait_action>(
                HPX_MOVE(unregistered), observer_handle);
        }
    }    // namespace

    hpx::future<void> unregister_activity_observer(
        hpx::id_type const& locality, hpx::id_type const& observer_handle)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::unregister_activity_observer",
                "The id passed as the first argument is not representing "
                "a locality");
        }
        if (!observer_handle)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::unregister_activity_observer",
                "The id passed as the second argument is not representing "
                "a valid observer handle");
        }

        return unregister_activity_observer_helper(locality, observer_handle);
    }

    void unregister_activity_observer(hpx::launch::sync_policy,
        hpx::id_type const& locality, hpx::id_type const& observer_handle,
        hpx::error_code& ec)
    {
        if (!hpx::naming::is_locality(locality))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::unregister_activity_observer",
                "The id passed as the first argument is not representing "
                "a locality");
            return;
        }
        if (!observer_handle)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::unregister_activity_observer",
                "The id passed as the second argument is not representing "
                "a valid observer handle");
            return;
        }

        unregister_activity_observer_helper(locality, observer_handle).get(ec);
    }

    // Local activity-observer unregistration
    void unregister_activity_observer(
        hpx::id_type const& observer_handle, hpx::error_code& ec)
    {
        if (!observer_handle)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::supervision::unregister_activity_observer",
                "The id passed as the first argument is not representing "
                "a valid observer handle");
            return;
        }

        get_supervision_manager().unregister_activity_observer(
            observer_handle, ec);
    }
}    // namespace hpx::supervision

#include <hpx/config/warnings_suffix.hpp>
