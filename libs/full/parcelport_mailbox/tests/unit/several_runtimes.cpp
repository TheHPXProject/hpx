//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A process can run HPX several times with different settings: a runtime that
// doesn't use the parcelport (GASNet, OpenSHMEM) must not take its number of
// localities from an earlier one that did, and a later one has to be able to
// use the parcelport again.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdint>
#include <string>
#include <vector>

std::uint32_t where()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(where)

std::uint32_t expected_localities = 0;

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    HPX_TEST_EQ(localities.size(), expected_localities);
    HPX_TEST_LT(hpx::get_locality_id(), expected_localities);

    for (hpx::id_type const& id : localities)
    {
        HPX_TEST_EQ(hpx::async(where_action(), id).get(),
            hpx::naming::get_locality_id_from_id(id));
    }
    return hpx::finalize();
}

void run(int argc, char** argv, std::uint32_t localities,
    std::vector<std::string> cfg)
{
    expected_localities = localities;

    // hpx_main runs on all localities
    cfg.emplace_back("hpx.run_hpx_main!=1");

    hpx::init_params params;
    params.cfg = cfg;
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
}

int main(int argc, char* argv[])
{
    // the command line selects the parcelport
    run(argc, argv, 2, {});

    // each process on its own, also if a batch system started two of them
    run(1, argv, 1,
        {"hpx.parcel.bootstrap!=tcp", "hpx.parcel.mpi.enable!=0",
            "hpx.parcel.lci.enable!=0", "hpx.parcel.lcw.enable!=0",
            "hpx.parcel.gasnet.enable!=0", "hpx.parcel.openshmem.enable!=0",
            "hpx.os_threads!=1", "hpx.ignore_batch_env!=1"});

    run(argc, argv, 2, {});

    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
