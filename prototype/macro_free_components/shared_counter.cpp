//  Copyright (c) 2026 Adhithya Ragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "shared_counter.hpp"

hpx::id_type create_in_library(hpx::id_type const& locality)
{
    return hpx::new_<shared_counter>(locality).get();
}

hpx::components::component_type type_in_library()
{
    return hpx::components::get_component_type<shared_counter>();
}

#if defined(USE_REGISTRATION_MACRO)
using shared_counter_type = hpx::components::component<shared_counter>;
HPX_REGISTER_COMPONENT(shared_counter_type, shared_counter)
#endif
