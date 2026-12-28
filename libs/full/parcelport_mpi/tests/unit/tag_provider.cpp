//  Copyright (c) 2026 Anna-Lena Roth
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The tags the MPI parcelport uses have to stay valid and must not repeat early
// if the counter they are derived from wraps around. They must also be
// distinguishable from the tags of the acknowledgement messages.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/mpi_base.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/parcelport_mpi/tag_provider.hpp>

#include <limits>
#include <set>

void test_tags(unsigned int start)
{
    using hpx::util::mpi_environment;

    hpx::parcelset::policies::mpi::tag_provider tags;
    tags.next_tag = start;
    std::set<int> used;
    for (int i = 0; i != 100; ++i)
    {
        int const tag = tags.get_next_tag();

        // tag 0 is reserved for the header messages
        HPX_TEST_LT(0, tag);
        HPX_TEST_LTE(tag, mpi_environment::MPI_MAX_TAG);
        HPX_TEST_EQ(tag & mpi_environment::MPI_ACK_TAG, 0);

        // messages that are sent shortly after each other need different tags
        HPX_TEST(used.insert(tag).second);
    }
}

int hpx_main()
{
    using hpx::util::mpi_environment;

    // all tags have to be supported by MPI
    void* max_tag = nullptr;
    int flag = 0;
    {
        // the parcelport may use MPI at the same time
        mpi_environment::scoped_lock l;
        MPI_Comm_get_attr(MPI_COMM_WORLD, MPI_TAG_UB, &max_tag, &flag);
    }
    HPX_TEST(flag);
    if (flag)
    {
        HPX_TEST_LTE(
            mpi_environment::MPI_MAX_TAG | mpi_environment::MPI_ACK_TAG,
            *static_cast<int*>(max_tag));
    }

    test_tags(0);
    test_tags(0x4000 - 50);
    test_tags(static_cast<unsigned int>(mpi_environment::MPI_MAX_TAG) - 50);
    test_tags(
        static_cast<unsigned int>((std::numeric_limits<int>::max)()) - 50);
    test_tags((std::numeric_limits<unsigned int>::max)() - 50);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
