//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/async_colocated/post_colocated.hpp>
#include <hpx/async_colocated/server/destroy_component.hpp>

#include <cstddef>
#include <cstdint>

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::components::server {

    ///////////////////////////////////////////////////////////////////////////
    void destroy_component(
        naming::gid_type const& gid, naming::address const& addr_)
    {
        // the cached address of a migratable component may be outdated
        naming::gid_type id = gid;
        if (naming::detail::is_migratable(id))
        {
            naming::detail::set_dont_store_in_cache(id);
        }

        naming::address addr(addr_);
        // The component lives here. This compares the whole gid of its host:
        // a component living in another component on this locality, e.g. a
        // storage, is deleted by that one (see below).
        if (addr.locality_ == agas::get_locality() ||
            agas::is_local_address_cached(id, addr))
        {
            // Check if component was migrated, we are not interested in pinning
            // the object as it is supposed to be destroyed anyway - that is, no
            // one else has a handle to it anymore

            // The object is local, we can destroy it locally...
            if (auto const r = agas::was_object_migrated(
                    gid, addr.address_, []() { return pinned_ptr(); });
                !r.first)
            {
                if (naming::refers_to_virtual_memory(gid))
                {
                    // simply delete the memory
                    delete[] hpx::bit_cast<std::uint8_t*>(
                        static_cast<std::size_t>(gid.get_lsb()));
                    return;
                }

                components::deleter(addr.type_)(gid, addr);

                LRT_(info).format(
                    "successfully destroyed component {} of type: {}", gid,
                    components::get_component_type_name(addr.type_));

                return;
            }

            // The address may have been resolved before the component migrated
            // away and back. Forwarding it unchanged would bring the request
            // straight back here with the same address, so look it up again
            // and retry once if it moved.
            naming::address current;
            error_code ec(throwmode::lightweight);
            if (agas::resolve_local(id, current, ec) && !ec &&
                current.address_ != addr.address_)
            {
                destroy_component(gid, current);
                return;
            }
        }

        // Otherwise its host deletes it: the runtime_support of the locality
        // it lives on, or a component it lives in (see component_host)
        if (addr.locality_ != agas::get_locality())
        {
            hpx::post<components::component_host::destroy_component_action>(
                hpx::id_type(
                    addr.locality_, hpx::id_type::management_type::unmanaged),
                gid, addr);
            return;
        }

        // It migrated away from here: send it to wherever AGAS says it lives
        // now, without waiting for the answer
        hpx::detail::post_colocated<
            components::component_host::destroy_component_action>(
            hpx::id_type(gid, hpx::id_type::management_type::unmanaged), gid,
            addr);
    }

    ///////////////////////////////////////////////////////////////////////////
    // initialize AGAS interface function pointers in components_base module
    struct HPX_EXPORT destroy_interface_function
    {
        destroy_interface_function()
        {
            agas::detail::destroy_component = &destroy_component;
        }
    };

    destroy_interface_function destroy_init;
}    // namespace hpx::components::server
