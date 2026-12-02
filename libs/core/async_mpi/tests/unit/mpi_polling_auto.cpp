//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Polling for MPI requests is enabled automatically: a future of a request
// becomes ready without enable_user_polling or init, after an
// enable_user_polling helper has gone out of scope (it used to disable the
// polling then), after finalize (which leaves polling enabled if it does not
// finalize MPI), and after the polling pool has been selected explicitly. A
// test that fails here hangs (the future never becomes ready) and times out.

#include <hpx/init.hpp>
#include <hpx/modules/async_mpi.hpp>
#include <hpx/modules/testing.hpp>

#include <mpi.h>

namespace mpix = hpx::mpi::experimental;

// Send a token around the ring of all ranks, waiting for the MPI requests
// through futures.
void exchange_ring_token(int tag)
{
    int rank = 0;
    int size = 0;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    int const right = (rank + 1) % size;
    int const left = (rank + size - 1) % size;

    int sent = rank;
    int received = -1;

    MPI_Request requests[2];
    MPI_Irecv(&received, 1, MPI_INT, left, tag, MPI_COMM_WORLD, &requests[0]);
    MPI_Isend(&sent, 1, MPI_INT, right, tag, MPI_COMM_WORLD, &requests[1]);

    mpix::get_future(requests[0]).get();
    mpix::get_future(requests[1]).get();

    HPX_TEST_EQ(received, left);
}

int hpx_main(int, char**)
{
    // nothing enables the polling explicitly
    exchange_ring_token(1);

    // the helper is not needed any more and does nothing when it goes away
    {
        mpix::enable_user_polling polling;
        exchange_ring_token(2);
    }
    exchange_ring_token(3);

    // finalize leaves polling enabled as it does not finalize MPI, which the
    // application initialized
    mpix::init(true);
    mpix::finalize();
    exchange_ring_token(4);

    // select the polling pool explicitly, by name and back to the default
    mpix::set_polling_pool("default");
    exchange_ring_token(5);

    mpix::set_polling_pool("");
    exchange_ring_token(6);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    int provided = MPI_THREAD_SINGLE;
    MPI_Init_thread(&argc, &argv, MPI_THREAD_MULTIPLE, &provided);
    HPX_TEST_EQ(provided, MPI_THREAD_MULTIPLE);

    // if this test is run with distributed runtime, we need to make sure
    // that all ranks run their main function
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.run_hpx_main!=1"};

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);

    HPX_TEST_EQ(MPI_Finalize(), MPI_SUCCESS);

    return hpx::util::report_errors();
}
