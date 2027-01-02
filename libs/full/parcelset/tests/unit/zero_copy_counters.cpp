//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_PARCELPORT_COUNTERS)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

struct receive_counters
{
    std::int64_t time = 0;
    std::int64_t parcels = 0;
    std::int64_t chunks = 0;
};

receive_counters get_receive_counters()
{
    auto const& runtime = hpx::get_runtime_distributed();
    auto const& ph = runtime.get_parcel_handler();
    auto const* parcel = runtime.get_config().get_section("hpx.parcel");
    receive_counters counters;
    for (auto const& [name, section] : parcel->get_sections())
    {
        if (section.has_entry("priority"))
        {
            counters.time += ph.get_receiving_time(name, false);
            counters.parcels += ph.get_parcel_receive_count(name, false);
            counters.chunks += ph.get_zchunks_recv_count(name, false);
        }
    }
    return counters;
}

struct received_data
{
    std::vector<char> first;
    std::vector<char> second;
    std::int64_t time_before = 0;
    std::int64_t parcels_before = 0;
    std::int64_t chunks_before = 0;

    template <typename Archive>
    void save(Archive& ar, unsigned) const
    {
        ar & first & second;
    }

    template <typename Archive>
    void load(Archive& ar, unsigned)
    {
        auto const counters = get_receive_counters();
        time_before = counters.time;
        parcels_before = counters.parcels;
        chunks_before = counters.chunks;
        ar & first & second;
        // This delay must be included when decoding precedes chunk reception.
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    HPX_SERIALIZATION_SPLIT_MEMBER()
};

std::int64_t check_received(received_data const& data)
{
    HPX_TEST(std::all_of(
        data.first.begin(), data.first.end(), [](char c) { return c == 'a'; }));
    HPX_TEST(std::all_of(data.second.begin(), data.second.end(),
        [](char c) { return c == 'b'; }));

    auto const counters = get_receive_counters();
    bool const optimized =
        hpx::get_config_entry("hpx.parcel.zero_copy_optimization", "1") !=
            "0" &&
        hpx::get_config_entry(
            "hpx.parcel.zero_copy_receive_optimization", "1") != "0" &&
        hpx::get_config_entry("hpx.parcel.array_optimization", "1") != "0";
    std::int64_t const elapsed = counters.time - data.time_before;
    if (optimized && !data.first.empty())
    {
        HPX_TEST_LTE(std::int64_t(20000000), elapsed);
        HPX_TEST_LTE(data.parcels_before + 1, counters.parcels);
        HPX_TEST_LTE(data.chunks_before + 2, counters.chunks);
    }
    return elapsed;
}
HPX_PLAIN_DIRECT_ACTION(check_received)

struct recording_parcelport
{
    hpx::parcelset::gatherer_nolock received;

    bool receives_device_memory() const
    {
        return false;
    }

    void add_received_data(hpx::parcelset::data_point const& data)
    {
        received.add_data(data);
    }

#if defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
    void add_received_data(char const*, hpx::parcelset::data_point const&) {}
#endif
};

void test_decode(std::size_t parcel_count, bool complete, bool optimize = true,
    std::size_t chunk_size = 10000)
{
    received_data const argument{std::vector<char>(chunk_size, 'a'),
        std::vector<char>(2 * chunk_size, 'b')};
    hpx::parcelset::parcel_buffer<> buffer;
    hpx::serialization::output_archive archive(
        buffer.data_, 0, &buffer.chunks_, nullptr, 128);
    archive << parcel_count;
    std::vector<hpx::parcelset::parcel> outgoing;
    outgoing.reserve(parcel_count);
    for (std::size_t i = 0; i != parcel_count; ++i)
    {
        auto destination = hpx::find_here().get_gid();
        hpx::naming::address address(destination,
            static_cast<hpx::naming::component_type>(
                hpx::components::component_enum_type::plain_function),
            nullptr);
        hpx::parcelset::parcel p(hpx::parcelset::detail::create_parcel::call(
            std::move(destination), std::move(address), check_received_action(),
            hpx::launch::async, argument));
        p.set_source_id(hpx::find_here());
        outgoing.push_back(std::move(p));
        archive << outgoing.back();
    }
    archive.flush();
    hpx::parcelset::detail::encode_finalize(buffer, archive.bytes_written());
    auto const num_chunks = buffer.num_chunks_.first;
    HPX_TEST_EQ(num_chunks, chunk_size == 0 ? 0 : 2 * parcel_count);

    std::vector<std::vector<char>> chunks;
    for (auto const& chunk : buffer.chunks_)
    {
        if (chunk.type_ != hpx::serialization::chunk_type::chunk_type_index)
        {
            auto const* data = static_cast<char const*>(chunk.data());
            chunks.emplace_back(data, data + chunk.size());
        }
    }
    buffer.chunks_.clear();
    for (auto& chunk : chunks)
    {
        buffer.chunks_.push_back(hpx::serialization::create_pointer_chunk(
            optimize ? nullptr : chunk.data(), chunk.size()));
    }
    buffer.data_point_ = hpx::parcelset::data_point{};
    buffer.data_point_.bytes_ = buffer.data_.size();
    buffer.data_point_.time_ = 17;

    recording_parcelport pp;
    if (!optimize)
    {
        auto parcels = hpx::parcelset::decode_parcels(pp, std::move(buffer));
        HPX_TEST_EQ(parcels.size(), parcel_count);
        HPX_TEST_EQ(pp.received.num_messages(false), std::int64_t(1));
        HPX_TEST_EQ(pp.received.num_parcels(false),
            static_cast<std::int64_t>(parcel_count));
        HPX_TEST_EQ(pp.received.total_time(false), std::int64_t(17));
        HPX_TEST_EQ(pp.received.num_zchunks(false),
            static_cast<std::int64_t>(num_chunks));
        return;
    }
    auto parcels = hpx::parcelset::decode_parcels_zero_copy(pp, buffer);
    HPX_TEST_EQ(parcels.size(), parcel_count);
    HPX_TEST_EQ(pp.received.num_messages(false), std::int64_t(0));
    HPX_TEST_EQ(pp.received.total_time(false), std::int64_t(0));
    HPX_TEST_EQ(buffer.data_point_.num_parcels_, parcel_count);
    HPX_TEST_EQ(
        buffer.data_point_.num_zchunks_, static_cast<std::int64_t>(num_chunks));
    HPX_TEST_LT(std::int64_t(0), buffer.data_point_.serialization_time_);
    HPX_TEST_LT(buffer.data_point_.raw_bytes_, parcel_count * 30000);

    if (complete)
    {
        std::size_t index = 0;
        for (auto& chunk : buffer.chunks_)
        {
            if (chunk.type_ != hpx::serialization::chunk_type::chunk_type_index)
            {
                HPX_TEST(chunk.data() != nullptr);
                std::copy(chunks[index].begin(), chunks[index].end(),
                    static_cast<char*>(chunk.data()));
                ++index;
            }
        }
        buffer.data_point_.time_ = 123456789;
        pp.add_received_data(buffer.data_point_);
        HPX_TEST_EQ(pp.received.num_messages(false), std::int64_t(1));
        HPX_TEST_EQ(pp.received.num_parcels(false),
            static_cast<std::int64_t>(parcel_count));
        HPX_TEST_EQ(pp.received.total_time(false), std::int64_t(123456789));
        HPX_TEST_EQ(pp.received.total_bytes(false),
            static_cast<std::int64_t>(buffer.data_.size()));
        HPX_TEST_EQ(pp.received.total_raw_bytes(false),
            static_cast<std::int64_t>(buffer.data_point_.raw_bytes_));
        HPX_TEST_EQ(pp.received.total_serialization_time(false),
            buffer.data_point_.serialization_time_);
        HPX_TEST_EQ(pp.received.num_zchunks(false),
            static_cast<std::int64_t>(num_chunks));
        HPX_TEST_EQ(pp.received.size_zchunks_total(false),
            static_cast<std::int64_t>(parcel_count * 30000));
    }
    else
    {
        // A decoded message dropped before completion must not be counted.
        parcels.clear();
        buffer.clear();
        HPX_TEST_EQ(pp.received.num_messages(false), std::int64_t(0));
    }
}

int hpx_main()
{
    test_decode(1, true);
    test_decode(3, true);
    test_decode(1, false);
    test_decode(2, true, false);
    test_decode(2, true, false, 0);

    auto const remotes = hpx::find_remote_localities();
    HPX_TEST_EQ(remotes.size(), std::size_t(1));
    for (auto const& id : remotes)
    {
        check_received_action()(id, received_data{});
        for (int i = 0; i != 3; ++i)
        {
            std::int64_t const elapsed = check_received_action()(id,
                received_data{std::vector<char>(10000, 'a'),
                    std::vector<char>(20000, 'b')});
            std::cout << "zero-copy receive " << i << ": " << elapsed
                      << " ns\n";
        }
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
