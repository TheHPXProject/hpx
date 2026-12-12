//  Copyright (c) 2026 Apoorv Shah
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "common_action.hpp"

#include <chrono>
#include <cstdint>
#include <vector>

int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST(!remotes.empty());

    if (!remotes.empty())
    {
        hpx::id_type const& remote = remotes.front();
        hpx::supervision::registry const r(remote);
        hpx::supervision::joined_peer const peer =
            r.join(hpx::launch::sync, remote);

        HPX_TEST_NEQ(peer.target, hpx::invalid_id);

        constexpr std::uint64_t epoch = 0;
        int const res =
            hpx::supervision::dispatch_work<my_action>(peer.target, epoch)
                .get();
        HPX_TEST_EQ(res, 42);
    }

    hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#endif
