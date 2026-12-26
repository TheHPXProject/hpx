//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include "shared_counter.hpp"

namespace app {

    hpx::id_type create_shared_counter(hpx::id_type const& locality)
    {
        return hpx::new_<shared_counter>(locality).get();
    }

    hpx::id_type create_shared_managed_counter(hpx::id_type const& locality)
    {
        return hpx::new_<shared_managed_counter>(locality).get();
    }

    hpx::components::component_type shared_counter_type()
    {
        return hpx::components::get_component_type<shared_counter>();
    }

    void const* shared_managed_counter_heap()
    {
        return &hpx::components::component_heap<
            shared_managed_counter::wrapping_type>();
    }
}    // namespace app
#endif
