//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/modules/format.hpp>
#include <hpx/parcelport_shm/locality.hpp>

#include <ostream>

namespace hpx::parcelset::policies::shm {

    std::ostream& operator<<(std::ostream& os, locality const& loc)
    {
        hpx::util::format_to(os, "{}:{:016x}", loc.rank_, loc.generation_);
        return os;
    }
}    // namespace hpx::parcelset::policies::shm

#endif
