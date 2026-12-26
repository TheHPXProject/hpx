//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2012-2026 Hartmut Kaiser
//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>

#include <hpx/agas_base/detail/hosted_locality_namespace.hpp>
#include <hpx/agas_base/server/locality_namespace.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace hpx::agas::detail {

    hosted_locality_namespace::hosted_locality_namespace(
        naming::address const& addr)
      : gid_(naming::gid_type(agas::locality_ns_msb, agas::locality_ns_lsb),
            hpx::id_type::management_type::unmanaged)
      , addr_(addr)
    {
    }

    std::uint32_t hosted_locality_namespace::allocate(
        parcelset::endpoints_type const& /* endpoints */,
        std::uint64_t /* count */, std::uint32_t /* num_threads */,
        naming::gid_type const& /* suggested_prefix */)
    {
        return 0;
    }

    bool hosted_locality_namespace::free(
        [[maybe_unused]] naming::gid_type const& locality)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::free_action action;
        return hpx::wait_or_handle_timeout(hpx::async(action, gid_, locality),
            "hosted_locality_namespace::free", hpx::agas::get_rpc_timeout());
#else
        HPX_ASSERT(false);
        return false;
#endif
    }

    void hosted_locality_namespace::release_name(
        [[maybe_unused]] naming::gid_type const& locality)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::release_name_action action;
        hpx::wait_or_handle_timeout(hpx::async(action, gid_, locality),
            "hosted_locality_namespace::release_name",
            hpx::agas::get_rpc_timeout());
#else
        HPX_ASSERT(false);
#endif
    }

    std::string hosted_locality_namespace::get_name(
        [[maybe_unused]] naming::gid_type const& locality)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::get_name_action action;
        return hpx::wait_or_handle_timeout(hpx::async(action, gid_, locality),
            "hosted_locality_namespace::get_name",
            hpx::agas::get_rpc_timeout());
#else
        HPX_ASSERT(false);
        return std::string();
#endif
    }

    std::vector<std::uint32_t> hosted_locality_namespace::localities()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::localities_action action;
        return hpx::wait_or_handle_timeout(hpx::async(action, gid_),
            "hosted_locality_namespace::localities",
            hpx::agas::get_rpc_timeout());
#else
        HPX_ASSERT(false);
        return std::vector<std::uint32_t>{};
#endif
    }

    parcelset::endpoints_type hosted_locality_namespace::resolve_locality(
        [[maybe_unused]] naming::gid_type const& locality)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        if (nullptr == threads::get_self_ptr())
        {
            // This should happen only during bootstrap. If it happens later
            // we're dealing with a disconnected locality.
            if (!hpx::is_starting())
            {
                return {};
            }
        }

        constexpr server::locality_namespace::resolve_locality_action action;
        return hpx::wait_or_handle_timeout(hpx::async(action, gid_, locality),
            "hosted_locality_namespace::resolve_locality",
            hpx::agas::get_rpc_timeout());
#else
        HPX_ASSERT(false);
        return parcelset::endpoints_type{};
#endif
    }

    std::uint32_t hosted_locality_namespace::get_num_localities()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::get_num_localities_action action;
        return hpx::wait_or_handle_timeout(hpx::async(action, gid_),
            "hosted_locality_namespace::get_num_localities",
            hpx::agas::get_rpc_timeout());
#else
        HPX_ASSERT(false);
        return std::uint32_t{};
#endif
    }

    hpx::future<std::uint32_t>
    hosted_locality_namespace::get_num_localities_async()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::get_num_localities_action action;
        return hpx::async(action, gid_);
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(std::uint32_t{});
#endif
    }

    std::vector<std::uint32_t> hosted_locality_namespace::get_num_threads()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::get_num_threads_action action;
        return hpx::wait_or_handle_timeout(hpx::async(action, gid_),
            "hosted_locality_namespace::get_num_threads",
            hpx::agas::get_rpc_timeout());
#else
        HPX_ASSERT(false);
        return std::vector<std::uint32_t>{};
#endif
    }

    hpx::future<std::vector<std::uint32_t>>
    hosted_locality_namespace::get_num_threads_async()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::get_num_threads_action action;
        return hpx::async(action, gid_);
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(std::vector<std::uint32_t>{});
#endif
    }

    std::uint32_t hosted_locality_namespace::get_num_overall_threads()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::get_num_overall_threads_action
            action;
        return hpx::wait_or_handle_timeout(hpx::async(action, gid_),
            "hosted_locality_namespace::get_num_overall_threads",
            hpx::agas::get_rpc_timeout());
#else
        HPX_ASSERT(false);
        return hpx::resource::get_num_threads();
#endif
    }

    hpx::future<std::uint32_t>
    hosted_locality_namespace::get_num_overall_threads_async()
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::locality_namespace::get_num_overall_threads_action
            action;
        return hpx::async(action, gid_);
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(std::uint32_t{});
#endif
    }
}    // namespace hpx::agas::detail

#endif
