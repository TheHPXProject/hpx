//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The localities agree on the ids of all actions while the runtime starts. The
// ids of one runtime must not be left over for the next one in the same process.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

std::uint32_t where()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(where)

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    HPX_TEST_EQ(localities.size(), std::size_t(2));

    for (hpx::id_type const& id : localities)
    {
        HPX_TEST_EQ(hpx::async(where_action(), id).get(),
            hpx::naming::get_locality_id_from_id(id));
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST_EQ(hpx::init(argc, argv), 0);
    }
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
