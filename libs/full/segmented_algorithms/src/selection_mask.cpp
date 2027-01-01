//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/parallel/segmented_algorithms/detail/selection.hpp>

namespace hpx::parallel::detail {
    struct selection_storage : components::component_base<selection_storage>
    {
        explicit selection_storage(selection_mask flags)
          : flags(HPX_MOVE(flags))
        {
        }

        selection_mask flags;
    };
}    // namespace hpx::parallel::detail

using segmented_selection_component =
    hpx::components::component<hpx::parallel::detail::selection_storage>;
HPX_REGISTER_COMPONENT(segmented_selection_component)

namespace hpx::parallel::detail {
    hpx::id_type store_selection_mask(selection_mask flags)
    {
        return hpx::local_new<selection_storage>(
            hpx::launch::sync, HPX_MOVE(flags));
    }

    selection_mask take_selection_mask(hpx::id_type const& id)
    {
        auto storage = hpx::get_ptr<selection_storage>(hpx::launch::sync, id);
        return HPX_MOVE(storage->flags);
    }
}    // namespace hpx::parallel::detail
#endif
