//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Polling for MPI requests is enabled automatically: a future of a request
// becomes ready without enable_user_polling or init, after an
// enable_user_polling helper has gone out of scope (it used to disable the
// polling then), also for requests queued while the helper existed, after
// finalize (which leaves polling enabled if it does not finalize MPI), and
// after the polling pool has been selected explicitly. A pool selected while a
// runtime ran is not used by a runtime started later on, which doesn't have
// that pool. A test that fails here hangs (the future never becomes ready) and
// times out, or reports the pool it could not find.

#include <hpx/init.hpp>
#include <hpx/modules/async_mpi.hpp>
#include <hpx/modules/testing.hpp>

#include <mpi.h>

#include <utility>

namespace mpix = hpx::mpi::experimental;

// Send a token around the ring of all ranks, the MPI requests waited for
// through futures.
struct ring_token
{
    explicit ring_token(int tag)
    {
        int rank = 0;
        int size = 0;
        MPI_Comm_rank(MPI_COMM_WORLD, &rank);
        MPI_Comm_size(MPI_COMM_WORLD, &size);

        int const right = (rank + 1) % size;
        left = (rank + size - 1) % size;
        sent = rank;

        MPI_Irecv(
            &received, 1, MPI_INT, left, tag, MPI_COMM_WORLD, &requests[0]);
        MPI_Isend(&sent, 1, MPI_INT, right, tag, MPI_COMM_WORLD, &requests[1]);
    }

    ring_token(ring_token const&) = delete;
    ring_token& operator=(ring_token const&) = delete;

    std::pair<hpx::future<void>, hpx::future<void>> get_futures()
    {
        return {mpix::get_future(requests[0]), mpix::get_future(requests[1])};
    }

    int left = 0;
    int sent = 0;
    int received = -1;
    MPI_Request requests[2];
};

void exchange_ring_token(int tag)
{
    ring_token token(tag);
    auto futures = token.get_futures();
    futures.first.get();
    futures.second.get();

    HPX_TEST_EQ(token.received, token.left);
}

int hpx_main(int, char**)
{
    // requests queued while the helper exists complete after the helper has
    // gone away, without any new request registering the polling again
    {
        ring_token token(7);
        std::pair<hpx::future<void>, hpx::future<void>> futures;
        {
            mpix::enable_user_polling polling;
            futures = token.get_futures();
        }
        futures.first.get();
        futures.second.get();

        HPX_TEST_EQ(token.received, token.left);
    }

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

// The runtimes started after the first one: with a pool named "polling" or
// without it.
void add_polling_pool(
    hpx::resource::partitioner& rp, hpx::program_options::variables_map const&)
{
    rp.create_thread_pool("polling");
    rp.add_resource(rp.numa_domains()[0].cores()[0].pus()[0], "polling");
}

int run_runtime(int argc, char* argv[], bool with_pool, bool select_pool,
    bool use_mpi, int tag)
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.run_hpx_main!=1", "hpx.os_threads=2"};
    if (with_pool)
    {
        init_args.rp_callback = &add_polling_pool;
    }

    return hpx::local::init(
        [=](int, char**) {
            if (select_pool)
            {
                mpix::set_polling_pool("polling");
            }
            if (use_mpi)
            {
                exchange_ring_token(tag);
            }
            return hpx::local::finalize();
        },
        argc, argv, init_args);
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

    // a pool selected and polled on while a runtime ran
    HPX_TEST_EQ(run_runtime(argc, argv, true, true, true, 8), 0);
    HPX_TEST_EQ(run_runtime(argc, argv, false, false, true, 9), 0);

    // a pool selected while a runtime ran, which waited for no request
    HPX_TEST_EQ(run_runtime(argc, argv, true, true, false, 10), 0);
    HPX_TEST_EQ(run_runtime(argc, argv, false, false, true, 11), 0);

    HPX_TEST_EQ(MPI_Finalize(), MPI_SUCCESS);

    return hpx::util::report_errors();
}
