//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/supervision/supervision_api.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <map>
#endif

namespace hpx::supervision::server {

    class HPX_EXPORT agent_component
      : public hpx::components::component_base<agent_component>
    {
    public:
        agent_component() = default;

        explicit agent_component(lifecycle_callback f) noexcept
          : f_(HPX_MOVE(f))
        {
        }

        // Invokes the callback with notify, unless the agent was deactivated
        // or notify is outdated: a non-terminal event of an epoch whose
        // terminal event (or that of a later epoch) the callback got already
        // for the same target (notify.actor).
        // The events published with the synchronous publish_event() aren't
        // ordered against those published in the background (see
        // supervision_manager::publish_event_in_background()), so a fence
        // (failed) may overtake a suspicion or a heartbeat of the same epoch
        // that was recorded before it. Such an event is dropped if it arrives
        // after the terminal one. The check is made when the callback is
        // entered, not for its whole run: a delivery that passed it before
        // the terminal event arrived may still be in its callback, or about
        // to enter it, when the terminal one is delivered, and then runs
        // after it. Ordering callback entries would mean holding a delivery
        // back until an earlier one has returned, and a fence must not wait
        // for a callback that blocks. The terminal event stays final either
        // way: the state of the target is terminal, and the callback can
        // check it with query_state(). Returns whether the agent stays
        // registered.
        bool invoke_if_active(lifecycle_event_notification const& notify);

        struct invoke_if_active_action
          : hpx::actions::make_action_t<
                decltype(&agent_component::invoke_if_active),
                &agent_component::invoke_if_active, invoke_if_active_action>
        {
        };

        void deactivate_and_wait();

        struct deactivate_and_wait_action
          : hpx::actions::make_action_t<
                decltype(&agent_component::deactivate_and_wait),
                &agent_component::deactivate_and_wait,
                deactivate_and_wait_action>
        {
        };

    private:
        void finish_delivery();

        lifecycle_callback f_;

        hpx::spinlock mtx_;
        hpx::lcos::local::detail::condition_variable cv_;
        bool active_ = true;
        std::size_t in_flight_ = 0;

        // For each target (lifecycle_event_notification::actor), the latest
        // epoch the callback got a terminal event for, see invoke_if_active().
        // Kept per target, as supervision_manager::register_observer() lets
        // one agent observe several targets: the end of one of them must not
        // hide the events of the others. A target without an entry had no
        // terminal event delivered yet. Entries are never removed; an agent
        // observes a few targets and goes away with its registration.
        // Guarded by mtx_.
        std::map<hpx::id_type, std::uint64_t> terminal_epochs_;
    };

    // Create a local agent wrapping the given function. Exported from the
    // module as well: the low-level supervision_manager::register_observer
    // takes such an agent, and one agent may be registered for several
    // targets that way.
    HPX_CXX_EXPORT HPX_EXPORT hpx::id_type create_agent(lifecycle_callback f);

}    // namespace hpx::supervision::server

HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::agent_component::invoke_if_active_action,
    agent_component_invoke_if_active_action)

HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::agent_component::deactivate_and_wait_action,
    agent_component_deactivate_and_wait_action)
