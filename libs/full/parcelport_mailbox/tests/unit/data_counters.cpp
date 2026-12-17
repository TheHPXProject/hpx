//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The performance counters of the mailbox parcelports show the parcels,
// messages and bytes that were sent and received.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING) &&       \
    defined(HPX_HAVE_PARCELPORT_COUNTERS)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

constexpr std::int64_t num_calls = 100;

// The bytes of a vector are part of the message if it is smaller than the
// zero-copy threshold. The counters don't include zero-copy chunks.
constexpr std::size_t vector_size = 512;

std::size_t size(std::vector<double> const& v)
{
    return v.size();
}
HPX_PLAIN_ACTION(size)

// the counter of the parcelport in use, e.g. 'parcels', 'count' and 'sent' for
// /parcels{locality#N/total}/count/gasnet/sent
std::int64_t read_counter(std::string const& object, std::string const& kind,
    std::string const& direction)
{
    std::string const name = hpx::util::format(
        "/{}{{locality#{}/total}}/{}/{}/{}", object, hpx::get_locality_id(),
        kind, hpx::get_config_entry("hpx.parcel.bootstrap", "tcp"), direction);
    hpx::performance_counters::performance_counter counter(name);
    return counter.get_value<std::int64_t>(hpx::launch::sync);
}

// parcels, messages, bytes and time
std::vector<std::int64_t> read_counters(std::string const& direction)
{
    return {read_counter("parcels", "count", direction),
        read_counter("messages", "count", direction),
        read_counter("data", "count", direction),
        read_counter("data", "time", direction)};
}
HPX_PLAIN_ACTION(read_counters)

// Wait (at most 10 s) until the counters show the calls below: a message may be
// counted after its effect is seen on the other locality. More parcels than
// those of the calls may have been sent.
void check_counters(hpx::id_type const& id, std::string const& direction,
    std::vector<std::int64_t> const& before)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    std::int64_t const bytes =
        num_calls * static_cast<std::int64_t>(vector_size * sizeof(double));

    std::vector<std::int64_t> now = read_counters_action()(id, direction);
    while ((now[0] - before[0] < num_calls || now[2] - before[2] < bytes) &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        now = read_counters_action()(id, direction);
    }

    HPX_TEST_LTE(num_calls, now[0] - before[0]);
    HPX_TEST_LT(std::int64_t(0), now[1] - before[1]);
    HPX_TEST_LTE(bytes, now[2] - before[2]);
    HPX_TEST_LT(std::int64_t(0), now[3] - before[3]);
}

int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST_EQ(remotes.size(), std::size_t(1));

    for (hpx::id_type const& id : remotes)
    {
        hpx::id_type const here = hpx::find_here();
        std::vector<std::int64_t> const sent =
            read_counters_action()(here, "sent");
        std::vector<std::int64_t> const received =
            read_counters_action()(id, "received");

        for (std::int64_t i = 0; i != num_calls; ++i)
        {
            HPX_TEST_EQ(size_action()(id, std::vector<double>(vector_size)),
                vector_size);
        }

        check_counters(here, "sent", sent);
        check_counters(id, "received", received);
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
