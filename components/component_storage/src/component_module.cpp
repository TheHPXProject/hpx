//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/runtime_components.hpp>

#include <hpx/components/component_storage/server/migrate_from_storage.hpp>
#include <hpx/components/component_storage/server/migrate_to_storage.hpp>

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
// Add factory registration functionality.
HPX_REGISTER_COMPONENT_MODULE()

using component_storage_type = hpx::components::server::component_storage;

// The storage is derived from component_host, which lets AGAS hand it the
// deletion of the objects it stores (see component_host.hpp).
HPX_REGISTER_DERIVED_COMPONENT_FACTORY(
    hpx::components::component<component_storage_type>,
    component_storage_factory, "hpx_components_component_host",
    hpx::components::factory_state::enabled)
HPX_DEFINE_GET_COMPONENT_TYPE(component_storage_type)

///////////////////////////////////////////////////////////////////////////////
HPX_REGISTER_ACTION(hpx::components::server::component_storage::store_action,
    component_storage_store_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::confirm_store_action,
    component_storage_confirm_store_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::migrate_to_here_action,
    component_storage_migrate_component_to_here_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::migrate_from_here_action,
    component_storage_migrate_component_from_here_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::remove_data_action,
    component_storage_remove_data_action)
HPX_REGISTER_ACTION(hpx::components::server::component_storage::get_data_action,
    component_storage_get_data_action)
HPX_REGISTER_ACTION(hpx::components::server::component_storage::get_info_action,
    component_storage_get_info_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::renew_credits_action,
    component_storage_renew_credits_action)
HPX_REGISTER_ACTION(hpx::components::server::component_storage::size_action,
    component_storage_size_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::allocate_restored_action,
    component_storage_allocate_restored_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::untranslated_action,
    component_storage_untranslated_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::bind_restored_action,
    component_storage_bind_restored_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::abort_restored_action,
    component_storage_abort_restored_action)
HPX_REGISTER_ACTION(
    hpx::components::server::component_storage::take_checkpoint_action,
    component_storage_take_checkpoint_action)
HPX_REGISTER_ACTION(
    hpx::components::server::resurrect_any_component_here_action,
    component_storage_resurrect_any_component_here_action)
HPX_REGISTER_ACTION(
    hpx::components::server::trigger_migrate_any_from_storage_here_action,
    component_storage_trigger_migrate_any_from_storage_here_action)
