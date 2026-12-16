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
#endif

namespace hpx::supervision::server {

    // Counterpart of agent_component used by
    // register_activity_observer()/unregister_activity_observer(). Mirrors
    // agent_component: delivery and deactivation are exposed as actions so that
    // registrations made against a remote locality's supervision manager can be
    // serviced there as well.
    class HPX_EXPORT activity_agent_component
      : public hpx::components::component_base<activity_agent_component>
    {
    public:
        activity_agent_component() = default;

        explicit activity_agent_component(activity_callback f) noexcept
          : f_(HPX_MOVE(f))
        {
        }

        bool invoke_if_active(activity_notification const& notify);

        struct invoke_if_active_action
          : hpx::actions::make_action_t<
                decltype(&activity_agent_component::invoke_if_active),
                &activity_agent_component::invoke_if_active,
                invoke_if_active_action>
        {
        };

        void deactivate_and_wait();

        struct deactivate_and_wait_action
          : hpx::actions::make_action_t<
                decltype(&activity_agent_component::deactivate_and_wait),
                &activity_agent_component::deactivate_and_wait,
                deactivate_and_wait_action>
        {
        };

    private:
        void finish_delivery();

        activity_callback f_;

        hpx::spinlock mtx_;
        hpx::lcos::local::detail::condition_variable cv_;
        bool active_ = true;
        std::size_t in_flight_ = 0;
    };

    // Create a local activity agent wrapping the given function
    HPX_EXPORT hpx::id_type create_activity_agent(activity_callback f);

    // Called once the manager has accepted unregistering the observer whose
    // agent is `agent`: finishes the delivery `own_delivery` the
    // unregistering thread runs (see detail::running_delivery()), and returns
    // a future that becomes ready once the agent's other callbacks have
    // returned.
    HPX_EXPORT hpx::future<void> drain_unregistered_activity_observer(
        std::uint64_t own_delivery, hpx::id_type const& agent);

}    // namespace hpx::supervision::server

HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::activity_agent_component::invoke_if_active_action,
    activity_agent_component_invoke_if_active_action)

HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::activity_agent_component::
        deactivate_and_wait_action,
    activity_agent_component_deactivate_and_wait_action)
