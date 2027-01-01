//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A /dev/shm that can't hold the segment of a run: a page larger than all of
// /dev/shm (hpx.parcel.shm.mtu). Each locality goes on without the
// shared-memory parcelport, and the localities exchange their messages over
// TCP.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <sys/statvfs.h>

std::uint32_t where()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(where, where_action)

int hpx_main()
{
    // the parcelport has disabled itself (see node_segments::init)
    HPX_TEST_EQ(
        hpx::get_config_entry("hpx.parcel.shm.enable", "1"), std::string("0"));

    std::vector<hpx::id_type> const others = hpx::find_remote_localities();
    HPX_TEST(!others.empty());
    std::ranges::for_each(others, [](hpx::id_type const& other) {
        HPX_TEST_EQ(hpx::async<where_action>(other).get(),
            hpx::naming::get_locality_id_from_id(other));
    });
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // posix_fallocate on tmpfs refuses a range larger than the file system
    // at once, without taking any of its memory
    struct statvfs st = {};
    HPX_TEST_EQ(::statvfs("/dev/shm", &st), 0);
    std::uint64_t const size =
        static_cast<std::uint64_t>(st.f_blocks) * st.f_frsize;
    std::uint64_t const mtu = (size / 8 + 1) * 8;

    hpx::init_params params;
    params.cfg = {"hpx.parcel.shm.mtu=" + std::to_string(mtu)};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
