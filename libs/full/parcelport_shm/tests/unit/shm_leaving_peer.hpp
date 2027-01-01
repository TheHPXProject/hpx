//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// What the test shm_leaving_peer and its worker share: the actions that each
// of them calls on the other, and the contents of the messages. Both
// programs include this, so both register the same actions.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/hpx.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

// The contents of a message: a sequence of 251 values, which doesn't divide
// the size of a page of the mailbox, starting at a value given by the seed
// and the size. A page that lands at the wrong place, or comes from another
// message, doesn't match.
inline std::vector<unsigned char> leaving_peer_pattern(
    std::size_t const seed, std::size_t const size)
{
    std::vector<unsigned char> data(size);
    std::ranges::generate(data, [v = (seed * 7 + size) % 251]() mutable {
        auto const value = static_cast<unsigned char>(v);
        v = v == 250 ? 0 : v + 1;
        return value;
    });
    return data;
}

// The shared-memory parcelport runs here, and the key of the application,
// which tells it apart from the others on the node: the localities of one
// application use the same one (see node_segments::init).
inline std::string leaving_peer_shm()
{
    return hpx::util::format("enable={} key={}-{}",
        hpx::get_config_entry("hpx.parcel.shm.enable", "1"),
        hpx::get_config_entry("hpx.agas.address", ""),
        hpx::get_config_entry("hpx.agas.port", ""));
}
HPX_PLAIN_ACTION(leaving_peer_shm, leaving_peer_shm_action)

// The messages that have arrived here, and those whose contents were wrong.
// Counts that publish no other data: relaxed accesses suffice.
inline std::atomic<std::size_t> leaving_peer_received{0};
inline std::atomic<std::size_t> leaving_peer_wrong{0};

inline bool leaving_peer_check(
    std::size_t const seed, std::vector<unsigned char> const& data)
{
    bool const right = data == leaving_peer_pattern(seed, data.size());
    HPX_TEST(right);
    leaving_peer_received.fetch_add(1, std::memory_order_relaxed);
    if (!right)
    {
        leaving_peer_wrong.fetch_add(1, std::memory_order_relaxed);
    }
    return right;
}

// a message that is sent without an answer (hpx::post_cb)
inline void leaving_peer_sink(
    std::size_t const seed, std::vector<unsigned char> const& data)
{
    leaving_peer_check(seed, data);
}
HPX_PLAIN_ACTION(leaving_peer_sink, leaving_peer_sink_action)

// The seed of the answer to a message: it differs from the seed of the
// message, so that the message sent back as it came doesn't match.
constexpr std::size_t leaving_peer_answer_seed(std::size_t const seed) noexcept
{
    return seed + 1000;
}

// A message that is answered with one of the same size, empty if the
// message wasn't right.
inline std::vector<unsigned char> leaving_peer_echo(
    std::size_t const seed, std::vector<unsigned char> const& data)
{
    if (!leaving_peer_check(seed, data))
    {
        return {};
    }
    return leaving_peer_pattern(leaving_peer_answer_seed(seed), data.size());
}
HPX_PLAIN_ACTION(leaving_peer_echo, leaving_peer_echo_action)

// Asks a worker to leave (hpx::disconnect), see the worker. A flag that
// publishes no other data: relaxed accesses suffice.
inline std::atomic<bool> leaving_peer_leave_requested{false};

inline void leaving_peer_leave()
{
    leaving_peer_leave_requested.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(leaving_peer_leave, leaving_peer_leave_action)
#endif
