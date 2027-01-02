//  Copyright (c) 2007-2022 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/naming_base/id_type.hpp>
#include <hpx/naming_base/unmanaged.hpp>

namespace hpx {

    hpx::id_type unmanaged(hpx::id_type const& id)
    {
        // only the credits and the lock bit belong to the original id, the
        // other internal bits describe the object the id refers to
        return hpx::id_type(
            naming::detail::strip_internal_bits_except_dont_cache_from_gid(
                id.get_msb()),
            id.get_lsb(), hpx::id_type::management_type::unmanaged);
    }
}    // namespace hpx

namespace hpx::naming {

    hpx::id_type unmanaged(hpx::id_type const& id)
    {
        return hpx::unmanaged(id);
    }
}    // namespace hpx::naming
