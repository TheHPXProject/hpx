//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// With hpx.parcel.mpi.sendimm=1 the MPI parcelport reuses the connections of
// completed sends to the same destination for the next ones. Every locality
// sends parcels of different sizes to every other locality at the same time,
// so the idle connections are to different destinations and a reused
// connection changes the size of its header (data piggybacked on the header,
// sent on its own, and zero-copy chunks), and checks what arrives.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/lcos.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <ranges>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
std::uint64_t checksum(std::vector<char> const& data)
{
    return std::accumulate(data.begin(), data.end(), std::uint64_t(0),
        [](std::uint64_t sum, char c) {
            return sum * 31 + static_cast<unsigned char>(c);
        });
}

std::uint64_t receive(std::vector<char> const& data)
{
    return checksum(data);
}
HPX_PLAIN_ACTION(receive)

// sizes below and above the piggyback limit and the zero-copy threshold
constexpr std::size_t sizes[] = {8, 300, 8100, 9000, 70000};
constexpr std::size_t num_sizes = sizeof(sizes) / sizeof(sizes[0]);

std::vector<char> payload(std::size_t i)
{
    std::vector<char> data(sizes[i % num_sizes]);
    std::iota(data.begin(), data.end(), static_cast<char>(i));
    return data;
}

// sends n parcels round robin to the other localities, waits for all of
// them, and returns how many results were wrong
std::size_t send_to_others(std::size_t n)
{
    std::vector<hpx::id_type> const others = hpx::find_remote_localities();
    if (others.empty())
    {
        return 0;
    }

    struct sent
    {
        hpx::future<std::uint64_t> result;
        std::uint64_t expected;
    };

    std::vector<sent> sends;
    sends.reserve(n);
    std::ranges::transform(std::views::iota(std::size_t(0), n),
        std::back_inserter(sends), [&](std::size_t i) {
            std::vector<char> data = payload(i);
            std::uint64_t const expected = checksum(data);
            return sent{hpx::async<receive_action>(
                            others[i % others.size()], HPX_MOVE(data)),
                expected};
        });

    return static_cast<std::size_t>(std::ranges::count_if(
        sends, [](sent& s) { return s.result.get() != s.expected; }));
}
HPX_PLAIN_ACTION(send_to_others)

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    HPX_TEST_LTE(std::size_t(2), localities.size());

    // a few rounds, each of all localities sending at the same time
    std::ranges::for_each(std::views::iota(0, 5), [&](int) {
        std::vector<hpx::future<std::size_t>> wrong;
        wrong.reserve(localities.size());
        std::ranges::transform(
            localities, std::back_inserter(wrong), [](hpx::id_type const& l) {
                return hpx::async<send_to_others_action>(l, 500);
            });
        std::ranges::for_each(wrong, [](hpx::future<std::size_t>& w) {
            HPX_TEST_EQ(w.get(), std::size_t(0));
        });
    });

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(
        hpx::init(argc, argv), 0, "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
#endif
