//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Locality 1 may start its next runtime while the previous one of locality 0 is
// still shutting down. It must not register with the old runtime, but wait for
// the next one.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

std::uint32_t where()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(where)

// runs on locality 0 only
int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    HPX_TEST_EQ(localities.size(), std::size_t(2));

    for (hpx::id_type const& id : localities)
    {
        HPX_TEST_EQ(hpx::async(where_action(), id).get(),
            hpx::naming::get_locality_id_from_id(id));
    }

    // The function runs after locality 1 was shut down, while this locality
    // still receives messages.
    HPX_TEST(hpx::register_on_exit(
        [] { std::this_thread::sleep_for(std::chrono::seconds(1)); }));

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
