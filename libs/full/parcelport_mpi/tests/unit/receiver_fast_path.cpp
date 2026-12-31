//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verifies the MPI parcelport receiver fast path (FIFO-head MPI_Test with
// sticky stalled-head MPI_Testany fallback + zero-copy piggybacked decode +
// spare buffer pool) under:
//  - bidirectional bursts of small piggybacked parcels across all localities
//  - threshold-boundary messages (near zero_copy_serialization_threshold)
//  - large multi-stage zero-copy messages (64 KiB) interleaved concurrently
//  - multi-threaded pool contention exceeding the spare buffer count

#include <hpx/config.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

std::uint64_t echo_sum(std::vector<std::uint64_t> const& v)
{
    return std::accumulate(v.begin(), v.end(), std::uint64_t(0));
}
HPX_PLAIN_ACTION(echo_sum, echo_sum_action)

std::uint64_t echo_scalar(std::uint64_t x)
{
    return x * 3 + 1;
}
HPX_PLAIN_DIRECT_ACTION(echo_scalar, echo_scalar_action)

int main()
{
    auto const locs = hpx::find_all_localities();
    std::size_t const n = locs.size();
    if (n < 2)
    {
        return hpx::util::report_errors();
    }

    std::size_t const me = hpx::get_locality_id();
    auto const& peer = locs[(me + 1) % n];

    // 1. Bidirectional burst of concurrent small direct-action RPCs
    //    (piggybacked fast path + spare buffer contention across localities).
    {
        constexpr std::size_t burst = 256;
        std::vector<hpx::future<std::uint64_t>> futs;
        futs.reserve(burst);
        for (std::size_t i = 0; i < burst; ++i)
        {
            futs.push_back(hpx::async<echo_scalar_action>(
                peer, static_cast<std::uint64_t>(i + me * 1000)));
        }
        for (std::size_t i = 0; i < burst; ++i)
        {
            std::uint64_t const arg = static_cast<std::uint64_t>(i + me * 1000);
            HPX_TEST_EQ(futs[i].get(), arg * 3 + 1);
        }
    }

    // 2. Mixed payload sizes spanning piggybacked, boundary, and multi-stage
    //    zero-copy receives simultaneously in flight across all peers.
    {
        std::vector<std::size_t> const counts = {
            1, 8, 128, 480, 512, 600, 2048, 8192};
        std::vector<hpx::future<std::uint64_t>> futs;
        std::vector<std::uint64_t> expected;
        for (int rep = 0; rep < 4; ++rep)
        {
            for (std::size_t const cnt : counts)
            {
                std::size_t const dst = (me + 1 + (cnt % (n - 1))) % n;
                std::vector<std::uint64_t> data(cnt);
                std::iota(data.begin(), data.end(), std::uint64_t(1));
                expected.push_back(static_cast<std::uint64_t>(cnt) *
                    static_cast<std::uint64_t>(cnt + 1) / 2);
                futs.push_back(
                    hpx::async<echo_sum_action>(locs[dst], HPX_MOVE(data)));
            }
        }
        for (std::size_t i = 0; i < futs.size(); ++i)
        {
            HPX_TEST_EQ(futs[i].get(), expected[i]);
        }
    }

    return hpx::util::report_errors();
}
