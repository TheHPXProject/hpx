//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>

#include <hpx/async_distributed/component_host.hpp>

namespace hpx::components {

    components::component_type component_host::get_component_type() noexcept
    {
        return components::get_component_type<component_host>();
    }

    void component_host::set_component_type(components::component_type type)
    {
        components::set_component_type<component_host>(type);
    }

    component_host::~component_host() = default;

    void component_host::destroy_component_nonvirt(
        naming::gid_type const& gid, naming::address const& addr)
    {
        destroy_component(gid, addr);
    }
}    // namespace hpx::components

HPX_REGISTER_ACTION_ID(
    hpx::components::component_host::destroy_component_action,
    component_host_destroy_component_action,
    hpx::actions::free_component_action_id)

HPX_DEFINE_COMPONENT_NAME(
    hpx::components::component_host, hpx_components_component_host)
HPX_DEFINE_GET_COMPONENT_TYPE_STATIC(hpx::components::component_host,
    to_int(hpx::components::component_enum_type::component_host))
