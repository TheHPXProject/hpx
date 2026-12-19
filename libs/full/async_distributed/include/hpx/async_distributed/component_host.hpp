//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file component_host.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/async_distributed/transfer_continuation_action.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::components {

    /// The base of components that other components live in, like they live
    /// on a locality, e.g. a component_storage.
    ///
    /// AGAS records the id of such a host instead of a locality for the
    /// components living in it. Everything AGAS would ask the runtime of a
    /// locality to do for one of them goes to its host instead. A host has to
    /// be the first base class of the component implementing it.
    HPX_CXX_EXPORT class HPX_EXPORT component_host
    {
    public:
        using wrapping_type = components::component<component_host>;
        using base_type_holder = component_host;

        static components::component_type get_component_type() noexcept;
        static void set_component_type(components::component_type type);

        virtual ~component_host();

        // A host is either a locality (its runtime_support) or a component,
        // its actions can be sent to both kinds of ids
        static constexpr bool is_target_valid(hpx::id_type const&) noexcept
        {
            return true;
        }

        /// Delete the component with the given id, which lives in this host.
        /// This is invoked once the last reference to it has gone away (see
        /// server::destroy_component, which does the same for components
        /// living on a locality).
        virtual void destroy_component(
            naming::gid_type const& gid, naming::address const& addr) = 0;

        // It is not possible to bind a virtual function to an action, the
        // action invokes this one, which forwards to the virtual one.
        void destroy_component_nonvirt(
            naming::gid_type const& gid, naming::address const& addr);

        HPX_DEFINE_COMPONENT_ACTION(
            component_host, destroy_component_nonvirt, destroy_component_action)
    };
}    // namespace hpx::components

#include <hpx/config/warnings_suffix.hpp>

HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::component_host::destroy_component_action,
    component_host_destroy_component_action)
