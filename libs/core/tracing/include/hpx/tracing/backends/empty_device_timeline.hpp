//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstdint>

namespace hpx::tracing {

    ////////////////////////////////////////////////////////////////////////////
    // Used without tracing and by the backends that have no timelines of
    // devices. Every call folds away.
    /// \cond NOINTERNAL
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] device_timeline
    {
        constexpr explicit device_timeline(char const*) noexcept {}

        device_timeline(device_timeline const&) = delete;
        device_timeline(device_timeline&&) = delete;
        device_timeline& operator=(device_timeline const&) = delete;
        device_timeline& operator=(device_timeline&&) = delete;

        ~device_timeline() = default;

        [[nodiscard]] static constexpr bool is_recording() noexcept
        {
            return false;
        }

        constexpr void zone(
            char const*, std::uint64_t, std::uint64_t) const noexcept
        {
        }
    };
    /// \endcond
}    // namespace hpx::tracing
