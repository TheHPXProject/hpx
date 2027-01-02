//  Copyright (c) 2027 vishwarup2925
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// On the zero-copy receive path, load_binary_chunk() records the address of
// each chunk inside the parcel being decoded. If decoding later fails, those
// parcels are destroyed. decode_message_zero_copy() must not leave the chunk
// table pointing into that freed memory: the parcelport still receives the
// chunk bytes after decode returns.
//
// Decode runs on the main OS thread, as a parcelport receive thread does.
// A failed decode reports the error to the runtime; that must not hide the
// chunk-table checks below.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_start.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

struct two_chunks
{
    std::vector<char> first;
    std::vector<char> second;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & first & second;
    }
};

void receive_two_chunks(two_chunks const&) {}
HPX_PLAIN_ACTION(receive_two_chunks)

struct recording_parcelport
{
    bool receives_device_memory() const
    {
        return false;
    }

    void add_received_data(hpx::parcelset::data_point const&) {}

#if defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
    void add_received_data(char const*, hpx::parcelset::data_point const&) {}
#endif
};

constexpr std::size_t chunk_bytes = 10000;

hpx::parcelset::parcel_buffer<> encode_two_chunk_parcel()
{
    two_chunks const argument{std::vector<char>(chunk_bytes, 'a'),
        std::vector<char>(chunk_bytes, 'b')};

    hpx::parcelset::parcel_buffer<> buffer;
    hpx::serialization::output_archive archive(
        buffer.data_, 0, &buffer.chunks_, nullptr, 128);

    std::size_t const parcel_count = 1;
    archive << parcel_count;

    auto destination = hpx::find_here().get_gid();
    hpx::naming::address address(destination,
        static_cast<hpx::naming::component_type>(
            hpx::components::component_enum_type::plain_function),
        nullptr);
    hpx::parcelset::parcel p(hpx::parcelset::detail::create_parcel::call(
        std::move(destination), std::move(address), receive_two_chunks_action(),
        hpx::launch::async, argument));
    p.set_source_id(hpx::find_here());
    archive << p;
    archive.flush();
    hpx::parcelset::detail::encode_finalize(buffer, archive.bytes_written());
    return buffer;
}

void prepare_zero_copy_receive(hpx::parcelset::parcel_buffer<>& buffer)
{
    auto const num_zero_copy_chunks =
        static_cast<std::size_t>(buffer.num_chunks_.first);
    buffer.chunks_.clear();
    buffer.chunks_.reserve(num_zero_copy_chunks);
    for (std::size_t i = 0; i != num_zero_copy_chunks; ++i)
    {
        auto const size =
            static_cast<std::size_t>(buffer.transmission_chunks_[i].second);
        buffer.chunks_.push_back(
            hpx::serialization::create_pointer_chunk(nullptr, size));
    }
}

void test_successful_decode_keeps_chunk_addresses()
{
    hpx::parcelset::parcel_buffer<> buffer;
    hpx::run_as_hpx_thread([&] { buffer = encode_two_chunk_parcel(); });
    HPX_TEST_EQ(buffer.num_chunks_.first, std::uint32_t(2));
    prepare_zero_copy_receive(buffer);

    recording_parcelport pp;
    auto parcels = hpx::parcelset::decode_parcels_zero_copy(pp, buffer);
    HPX_TEST_EQ(parcels.size(), std::size_t(1));

    std::size_t placed = 0;
    for (auto const& chunk : buffer.chunks_)
    {
        if (chunk.type_ != hpx::serialization::chunk_type::chunk_type_index)
        {
            HPX_TEST(chunk.data() != nullptr);
            ++placed;
        }
    }
    HPX_TEST_EQ(placed, std::size_t(2));
}

void test_failed_decode_clears_chunk_addresses()
{
    hpx::parcelset::parcel_buffer<> buffer;
    hpx::run_as_hpx_thread([&] { buffer = encode_two_chunk_parcel(); });
    HPX_TEST_EQ(buffer.num_chunks_.first, std::uint32_t(2));

    // The first chunk is placed, then the second chunk fails the size
    // match in load_binary_chunk(). The decoded parcel is destroyed, but
    // the first chunk address still refers into that parcel unless decode
    // clears it.
    buffer.transmission_chunks_[1].second += 1;
    prepare_zero_copy_receive(buffer);

    recording_parcelport pp;
    auto parcels = hpx::parcelset::decode_parcels_zero_copy(pp, buffer);
    HPX_TEST(parcels.empty());

    std::size_t cleared = 0;
    for (auto const& chunk : buffer.chunks_)
    {
        if (chunk.type_ != hpx::serialization::chunk_type::chunk_type_index)
        {
            HPX_TEST(chunk.data() == nullptr);
            ++cleared;
        }
    }
    HPX_TEST_EQ(cleared, std::size_t(2));
}

int main(int argc, char* argv[])
{
    if (!hpx::start(nullptr, argc, argv))
    {
        return 1;
    }

    test_successful_decode_keeps_chunk_addresses();
    test_failed_decode_clears_chunk_addresses();

    // A failed decode reports a serialization error and asks the runtime to
    // stop. The chunk-table checks have already run.
    try
    {
        hpx::finalize();
    }
    catch (...)
    {
    }
    try
    {
        hpx::stop();
    }
    catch (...)
    {
    }
    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
