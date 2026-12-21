//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

namespace hpx::components {

    /// This hook can be inserted into the derivation chain of any component for
    /// it to be saved to a checkpoint together with the components that refer
    /// to it. The only other requirement is that the component can be
    /// serialized.
    ///
    /// Components that support migration (see migration_support) don't need
    /// this, they can be saved if they can be serialized. Those are saved while
    /// none of their actions is running. Nothing holds back the actions of
    /// other components while they are saved: their serialization function has
    /// to be safe to run concurrently with the component's actions.
    HPX_CXX_EXPORT template <typename BaseComponent>
    struct checkpoint_support : BaseComponent
    {
        using BaseComponent::BaseComponent;

        checkpoint_support() = default;

        // This component type can be saved to a checkpoint.
        [[nodiscard]] static constexpr bool supports_checkpoint() noexcept
        {
            return true;
        }
    };
}    // namespace hpx::components
