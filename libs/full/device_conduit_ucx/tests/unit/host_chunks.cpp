//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Host chunks through the UCX device conduit: with
// hpx.parcel.conduit_host_chunks=1 the conduit also moves the zero-copy
// chunks of host memory of at least hpx.parcel.conduit_host_threshold bytes
// whose objects accept the data after their de-serialization (arrays: here
// std::vector and serialize_buffer), between localities whose endpoints say
// they receive them that way. Smaller chunks go through the parcelport. The
// test checks the data of arguments and results, many calls in flight in
// both directions, and the conduit's statistics on both sides (and its
// performance counters, where HPX has the parcelport counters, also reading
// them with a reset).

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
#include <hpx/include/performance_counters.hpp>
#endif

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

constexpr std::size_t threshold = 65536;

///////////////////////////////////////////////////////////////////////////////
std::vector<int> pattern(std::size_t const count, int const first)
{
    std::vector<int> v(count);
    std::iota(v.begin(), v.end(), first);
    return v;
}

// checks its argument (the data has arrived when the action runs), returns
// data of the same size
std::vector<int> echo(std::vector<int> const& v, std::size_t count, int first)
{
    HPX_TEST(v == pattern(count, first));
    return pattern(count, first + 1);
}
HPX_PLAIN_ACTION(echo)

using buffer_type = hpx::serialization::serialize_buffer<char>;

buffer_type echo_buffer(buffer_type const& b, std::size_t size, char first)
{
    HPX_TEST_EQ(b.size(), size);
    bool ok = true;
    for (std::size_t i = 0; i != b.size(); ++i)
    {
        ok = ok && b[i] == static_cast<char>(first + i % 61);
    }
    HPX_TEST(ok);

    buffer_type result(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        result[i] = static_cast<char>(first + 1 + i % 61);
    }
    return result;
}
HPX_PLAIN_ACTION(echo_buffer)

// the conduit's statistics on this locality
std::pair<std::uint64_t, std::uint64_t> conduit_chunks()
{
    auto const* conduit = hpx::parcelset::get_device_conduit();
    if (conduit == nullptr)
    {
        return {0, 0};
    }
    auto const s = conduit->statistics();
    return {s.chunks_sent, s.chunks_received};
}
HPX_PLAIN_ACTION(conduit_chunks)

// waits (at most 10 s) until the conduit's sends from this locality to 'peer'
// have completed. A send is counted in its completion, which runs deferred
// and may run after the call that started it has returned; the peer counts
// the chunk when it arrives, before the message runs, so before that call
// returns. The test runs on two localities, so every chunk sent here is
// received there: the sends have completed once the chunks sent here reach
// the chunks received there.
bool sends_completed(hpx::id_type const& peer)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (conduit_chunks().first != conduit_chunks_action()(peer).second)
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}
HPX_PLAIN_ACTION(sends_completed)

// the sends of both localities have completed
bool all_sends_completed(hpx::id_type const& peer)
{
    return sends_completed(peer) &&
        sends_completed_action()(peer, hpx::find_here());
}

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
// a performance counter of the conduit on this locality, e.g. 'count' and
// 'sent' for /device_conduit{locality#N/total}/count/ucx/sent
std::uint64_t conduit_counter(
    char const* kind, char const* direction, bool const reset = false)
{
    std::string const name = "/device_conduit{locality#" +
        std::to_string(hpx::get_locality_id()) + "/total}/" + kind + "/" +
        hpx::parcelset::get_device_conduit()->name() + "/" + direction;
    hpx::performance_counters::performance_counter counter(name);
    return counter.get_value<std::uint64_t>(hpx::launch::sync, reset);
}

// the counters show the conduit's statistics (no data moves meanwhile)
void check_counters(hpx::id_type const& peer)
{
    // the sends of the calls before are counted
    HPX_TEST(sends_completed(peer));
    auto const s = hpx::parcelset::get_device_conduit()->statistics();
    HPX_TEST_EQ(conduit_counter("count", "sent"), s.chunks_sent);
    HPX_TEST_EQ(conduit_counter("count", "received"), s.chunks_received);
    HPX_TEST_EQ(conduit_counter("data", "sent"), s.bytes_sent);
    HPX_TEST_EQ(conduit_counter("data", "received"), s.bytes_received);
    HPX_TEST_EQ(conduit_counter("time", "sent"), s.send_time);
    HPX_TEST_EQ(conduit_counter("time", "received"), s.receive_time);
    HPX_TEST(s.chunks_sent != 0);
    HPX_TEST(s.chunks_received != 0);
    HPX_TEST(s.send_time != 0);
    HPX_TEST(s.receive_time != 0);
}
HPX_PLAIN_ACTION(check_counters)

// the four counters on this locality (chunks sent and received, bytes sent
// and received), read with or without a reset
std::vector<std::uint64_t> read_counters(bool const reset)
{
    return {conduit_counter("count", "sent", reset),
        conduit_counter("count", "received", reset),
        conduit_counter("data", "sent", reset),
        conduit_counter("data", "received", reset)};
}
HPX_PLAIN_ACTION(read_counters)

// waits until the counters on 'id' show 'expected': a sent chunk is counted
// when its send completes, which may be after the receiver used the data
std::vector<std::uint64_t> wait_for_counters(
    hpx::id_type const& id, std::vector<std::uint64_t> const& expected)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    std::vector<std::uint64_t> values = read_counters_action()(id, false);
    while (values != expected && std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        values = read_counters_action()(id, false);
    }
    return values;
}
#endif

// host chunks go to 'locality_id' through the conduit once it has checked
// that it reaches it, which it starts when a message has one (they go
// through the parcelport until then)
bool wait_for_host_chunks(std::uint32_t const locality_id)
{
    auto* conduit = hpx::parcelset::get_device_conduit();
    hpx::id_type const id = hpx::naming::get_id_from_locality_id(locality_id);
    std::size_t const count = threshold / sizeof(int);
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!conduit->host_chunks_ready(locality_id))
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        HPX_TEST(echo_action()(id, pattern(count, 3), count, 3) ==
            pattern(count, 4));
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}
HPX_PLAIN_ACTION(wait_for_host_chunks)

// many calls with large vectors to 'target' at once
void echo_many(hpx::id_type const& target, std::size_t const calls)
{
    std::vector<hpx::future<std::vector<int>>> results;
    for (std::size_t i = 0; i != calls; ++i)
    {
        std::size_t const count = threshold / sizeof(int) + i * 1000;
        results.push_back(hpx::async<echo_action>(target,
            pattern(count, static_cast<int>(i)), count, static_cast<int>(i)));
    }
    for (std::size_t i = 0; i != calls; ++i)
    {
        std::size_t const count = threshold / sizeof(int) + i * 1000;
        HPX_TEST(results[i].get() == pattern(count, static_cast<int>(i) + 1));
    }
}
HPX_PLAIN_ACTION(echo_many)

// the write handler of a parcel whose argument the conduit moves runs once
// the conduit has sent it (the handler may release the argument's memory);
// the handler may run on a thread of the parcelport or of the conduit
void test_write_handler_after_conduit(hpx::id_type const& id)
{
    auto const* conduit = hpx::parcelset::get_device_conduit();
    HPX_TEST(all_sends_completed(id));
    std::uint64_t const before = conduit_chunks().first;

    auto const sent = std::make_shared<std::atomic<std::uint64_t>>(0);
    auto const called = std::make_shared<std::atomic<bool>>(false);
    std::size_t const count = (std::size_t(4) << 20) / sizeof(int);
    hpx::post_cb<echo_action>(
        id,
        [sent, called, conduit](
            std::error_code const& ec, hpx::parcelset::parcel const&) {
            HPX_TEST(!ec);
            sent->store(conduit->statistics().chunks_sent);
            called->store(true);
        },
        pattern(count, 3), count, 3);

    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!called->load() && std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST(called->load());

    // the argument's chunk is counted when the handler runs
    HPX_TEST_LT(before, sent->load());
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    auto const* conduit = hpx::parcelset::get_device_conduit();
    HPX_TEST(conduit != nullptr);
    if (conduit == nullptr)
    {
        return hpx::finalize();
    }
    HPX_TEST_EQ(conduit->name(), std::string("ucx"));
    HPX_TEST(conduit->moves_host_memory());

    // two localities (see sends_completed)
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST_EQ(remotes.size(), std::size_t(1));
    for (hpx::id_type const& id : remotes)
    {
        // both ways checked (the first host chunks go through the
        // parcelport meanwhile)
        HPX_TEST(
            wait_for_host_chunks(hpx::naming::get_locality_id_from_id(id)));
        HPX_TEST(wait_for_host_chunks_action()(id, hpx::get_locality_id()));

        // below the threshold: through the parcelport (the sends of the
        // checks above counted first)
        HPX_TEST(all_sends_completed(id));
        auto const before = conduit_chunks();
        auto const remote_before = conduit_chunks_action()(id);
        {
            std::size_t const count = threshold / sizeof(int) / 4;
            HPX_TEST(echo_action()(id, pattern(count, 7), count, 7) ==
                pattern(count, 8));
        }
        HPX_TEST(all_sends_completed(id));
        HPX_TEST(conduit_chunks() == before);
        HPX_TEST(conduit_chunks_action()(id) == remote_before);

        // at or above it: through the conduit, the argument and the result
        for (std::size_t count :
            {threshold / sizeof(int), (std::size_t(8) << 20) / sizeof(int) + 3})
        {
            HPX_TEST(echo_action()(id, pattern(count, 1), count, 1) ==
                pattern(count, 2));
        }
        {
            std::size_t const size = std::size_t(1) << 20;
            buffer_type b(size);
            for (std::size_t i = 0; i != size; ++i)
            {
                b[i] = static_cast<char>('a' + i % 61);
            }
            buffer_type const r = echo_buffer_action()(id, b, size, 'a');
            HPX_TEST_EQ(r.size(), size);
            bool ok = true;
            for (std::size_t i = 0; i != size; ++i)
            {
                ok = ok && r[i] == static_cast<char>('b' + i % 61);
            }
            HPX_TEST(ok);
        }

        // three arguments sent and three results received here, the other
        // way round there
        HPX_TEST(all_sends_completed(id));
        auto const after = conduit_chunks();
        auto const remote_after = conduit_chunks_action()(id);
        HPX_TEST_EQ(after.first - before.first, std::uint64_t(3));
        HPX_TEST_EQ(after.second - before.second, std::uint64_t(3));
        HPX_TEST_EQ(remote_after.first - remote_before.first, std::uint64_t(3));
        HPX_TEST_EQ(
            remote_after.second - remote_before.second, std::uint64_t(3));

        test_write_handler_after_conduit(id);
    }

    // many calls in flight, all localities calling all others
    std::vector<hpx::future<void>> busy;
    for (hpx::id_type const& from : hpx::find_all_localities())
    {
        for (hpx::id_type const& to : hpx::find_all_localities())
        {
            if (from != to)
            {
                busy.push_back(hpx::async<echo_many_action>(from, to, 32));
            }
        }
    }
    hpx::wait_all(busy);
    for (auto& f : busy)
    {
        HPX_TEST(!f.has_exception());
    }

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
    for (hpx::id_type const& id : remotes)
    {
        check_counters(id);
        check_counters_action()(id, hpx::find_here());
    }

    // a read with a reset starts the counters from there: one more call
    // moves one chunk each way
    for (hpx::id_type const& id : remotes)
    {
        hpx::id_type const here = hpx::find_here();
        // the sends before are counted before the reset
        HPX_TEST(all_sends_completed(id));
        read_counters_action()(here, true);
        read_counters_action()(id, true);

        std::size_t const count = threshold / sizeof(int);
        HPX_TEST(echo_action()(id, pattern(count, 5), count, 5) ==
            pattern(count, 6));

        std::uint64_t const bytes = count * sizeof(int);
        std::vector<std::uint64_t> const expected = {1, 1, bytes, bytes};
        HPX_TEST(wait_for_counters(here, expected) == expected);
        HPX_TEST(wait_for_counters(id, expected) == expected);
    }
#endif

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params params;
    params.cfg = {"hpx.parcel.device_conduit=ucx",
        "hpx.parcel.conduit_host_chunks=1",
        "hpx.parcel.conduit_host_threshold=" + std::to_string(threshold)};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
    return hpx::util::report_errors();
}
#endif
