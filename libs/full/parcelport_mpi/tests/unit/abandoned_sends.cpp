//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The MPI parcelport stops and gives up on a message whose destination doesn't
// receive (see mpi::sender::abandon): the parcelport gets its connection back
// at once, but the write handler, which may release the memory being sent, is
// called only after MPI is done with it. The destination still gets the whole
// message once it goes on.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/mpi_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/parcelport_mpi/header.hpp>
#include <hpx/parcelport_mpi/sender.hpp>

#include <mpi.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace mpi = hpx::parcelset::policies::mpi;

// large enough for MPI to wait for the receive
constexpr std::size_t message_size = std::size_t(16) * 1024 * 1024;

void send(hpx::parcelset::parcelport& pp)
{
    mpi::sender sender;
    auto connection = sender.create_connection(1, &pp, false);
    connection->buffer_.data_.assign(message_size, 'x');
    connection->buffer_.size_ = message_size;
    connection->buffer_.data_size_ = message_size;

    int written = 0;
    int returned = 0;
    std::error_code reason;
    bool const done = connection->async_write(
        [&](std::error_code const& ec) {
            HPX_TEST(!ec);
            ++written;
        },
        [&](std::error_code const& ec, hpx::parcelset::locality const&,
            std::shared_ptr<mpi::sender_connection> const&) {
            reason = ec;
            ++returned;
        });
    connection.reset();
    HPX_TEST(!done);

    auto const end =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (std::chrono::steady_clock::now() < end)
    {
        sender.background_work();
    }
    HPX_TEST_EQ(sender.pending(), std::size_t(1));

    sender.abandon(hpx::error_code(
        hpx::error::network_error, hpx::throwmode::lightweight));
    HPX_TEST_EQ(sender.pending(), std::size_t(0));
    HPX_TEST_EQ(returned, 1);
    HPX_TEST(static_cast<bool>(reason));
    HPX_TEST_EQ(written, 0);
    HPX_TEST(!sender.background_work());

    // the destination goes on
    MPI_Send(nullptr, 0, MPI_BYTE, 1, 1, MPI_COMM_WORLD);
    auto const limit =
        std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (written == 0 && std::chrono::steady_clock::now() < limit)
    {
        sender.progress_abandoned();
    }
    HPX_TEST_EQ(written, 1);
    HPX_TEST_EQ(returned, 1);
    HPX_TEST_EQ(sender.leak_abandoned(), std::size_t(0));
}

void receive(hpx::parcelset::parcelport& pp)
{
    MPI_Recv(nullptr, 0, MPI_BYTE, 0, 1, MPI_COMM_WORLD, MPI_STATUS_IGNORE);

    MPI_Comm const comm = hpx::util::mpi_environment::communicator();
    std::vector<char> buffer(mpi::header::get_max_header_size(
        pp.get_zero_copy_serialization_threshold()));
    MPI_Recv(buffer.data(), static_cast<int>(buffer.size()), MPI_BYTE, 0, 0,
        comm, MPI_STATUS_IGNORE);
    mpi::header const header(buffer.data());

    std::vector<char> data(message_size);
    MPI_Recv(data.data(), static_cast<int>(data.size()), MPI_BYTE, 0,
        header.get_tag(), comm, MPI_STATUS_IGNORE);
    HPX_TEST(std::ranges::all_of(data, [](char c) { return c == 'x'; }));
}

// The sender needs a parcelport for its settings. The test keeps the one of the
// runtime, and runs once the runtime has stopped.
std::shared_ptr<hpx::parcelset::parcelport> parcelport;

int hpx_main()
{
    parcelport =
        hpx::parcelset::get_parcel_handler().get_bootstrap_parcelport();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // initialized here, MPI isn't finalized with the runtime
    int provided = 0;
    MPI_Init_thread(&argc, &argv, MPI_THREAD_MULTIPLE, &provided);

    std::vector<std::string> const config{"hpx.run_hpx_main!=1"};
    hpx::init_params params;
    params.cfg = config;
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);

    int rank = 0;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    HPX_TEST(parcelport != nullptr);
    if (parcelport)
    {
        // the parcelport still has receives posted, which would take the
        // message: use another communicator
        MPI_Comm comm = MPI_COMM_NULL;
        MPI_Comm_dup(MPI_COMM_WORLD, &comm);
        std::swap(comm, hpx::util::mpi_environment::communicator());

        if (rank == 0)
        {
            send(*parcelport);
        }
        else
        {
            receive(*parcelport);
        }
        MPI_Barrier(MPI_COMM_WORLD);

        std::swap(comm, hpx::util::mpi_environment::communicator());
        MPI_Comm_free(&comm);
    }

    parcelport.reset();
    MPI_Finalize();
    return hpx::util::report_errors();
}
#endif
