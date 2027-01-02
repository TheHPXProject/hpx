//  Copyright (c) 2026 Khushvendra Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An input_archive receives, next to the data stream, a table of
// serialization_chunks. On the wire both come from the sending side and can
// disagree with each other. Such a mismatch must make the archive fail with a
// serialization_error, not index the chunk table out of bounds or use an
// index chunk as a pointer.

#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

using hpx::serialization::chunk_type;
using hpx::serialization::serialization_chunk;

// A chunk table whose accounted-for byte count is smaller than the real data
// stream must be rejected rather than drive an out-of-bounds chunk index.
void test_short_chunk_table_is_rejected()
{
    // a valid archive byte stream, produced without chunks so every byte is
    // inline in the buffer
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive oarchive(buffer);
        int const value = 123;
        oarchive << value;
    }
    HPX_TEST(buffer.size() > std::size_t(1));

    // a single index chunk of size 1 accounts for only one byte of the
    // stream. The input_archive constructor already reads several header
    // bytes through the chunk-tracking path, so after the first byte the
    // chunk index runs off the end of this one-entry table while the archive
    // is still being built.
    std::vector<serialization_chunk> chunks;
    chunks.push_back(hpx::serialization::create_index_chunk(0, 1));

    bool rejected = false;
    try
    {
        hpx::serialization::input_archive iarchive(
            buffer, buffer.size(), &chunks);
        int value = 0;
        iarchive >> value;
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::serialization_error);
        rejected = true;
    }

    HPX_TEST(rejected);
}

///////////////////////////////////////////////////////////////////////////////
constexpr std::size_t threshold = 128;
constexpr std::size_t data_size = 1024;

// One block of data that is sent as a zero-copy chunk.
struct one_chunk
{
    std::vector<char> data = std::vector<char>(data_size, 'x');

    template <typename Archive>
    void save(Archive& ar, unsigned) const
    {
        ar.save_binary_chunk(
            hpx::serialization::detail::fundamental_types::none, data.data(),
            data.size());
    }

    template <typename Archive>
    void load(Archive& ar, unsigned)
    {
        ar.load_binary_chunk(
            hpx::serialization::detail::fundamental_types::none, data.data(),
            data.size(), false);
    }

    HPX_SERIALIZATION_SPLIT_MEMBER()
};

// A message carrying one_chunk: the data stream, the chunk table produced
// alongside it, and the position of the data chunk in that table.
struct sent_message
{
    one_chunk out;
    std::vector<char> buffer;
    std::vector<serialization_chunk> chunks;
    std::size_t data_chunk = 0;

    sent_message()
    {
        out.data.assign(data_size, 'd');
        {
            hpx::serialization::output_archive oarchive(
                buffer, 0U, &chunks, nullptr, threshold);
            oarchive << out;
        }

        auto const it =
            std::find_if(chunks.begin(), chunks.end(), [](auto const& c) {
                return c.type_ != chunk_type::chunk_type_index;
            });
        HPX_TEST(it != chunks.end());
        data_chunk = static_cast<std::size_t>(it - chunks.begin());
    }
};

// Reads the message's data stream with the given chunk table. Returns the
// message of the serialization_error this raises, or an empty string.
std::string load_error(sent_message& message,
    std::vector<serialization_chunk> chunks, one_chunk& in)
{
    try
    {
        hpx::serialization::input_archive iarchive(
            message.buffer, message.buffer.size(), &chunks);
        iarchive >> in;
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::serialization_error);
        return e.what();
    }
    return {};
}

// The table produced with the data stream reads back fine, which shows the
// failures below come from the changes made to the table.
void test_matching_chunk_table_is_accepted()
{
    sent_message message;
    one_chunk in;

    HPX_TEST(load_error(message, message.chunks, in).empty());
    HPX_TEST(in.data == message.out.data);
}

// A table that ends before the data chunk the stream refers to must not be
// indexed past its end.
void test_missing_data_chunk_is_rejected()
{
    sent_message message;
    one_chunk in;

    std::vector<serialization_chunk> const truncated(message.chunks.begin(),
        message.chunks.begin() +
            static_cast<std::ptrdiff_t>(message.data_chunk));

    std::string const error = load_error(message, truncated, in);
    HPX_TEST(error.find("structure mismatch") != std::string::npos);
}

// An index chunk where the stream expects a data chunk must not have its
// index used as a pointer.
void test_index_chunk_in_place_of_data_chunk_is_rejected()
{
    sent_message message;
    one_chunk in;

    std::vector<serialization_chunk> chunks = message.chunks;
    chunks[message.data_chunk] = hpx::serialization::create_index_chunk(
        0, chunks[message.data_chunk].size_);

    std::string const error = load_error(message, chunks, in);
    HPX_TEST(error.find("chunk type mismatch") != std::string::npos);
}

int main()
{
    test_short_chunk_table_is_rejected();
    test_matching_chunk_table_is_accepted();
    test_missing_data_chunk_is_rejected();
    test_index_chunk_in_place_of_data_chunk_is_rejected();

    return hpx::util::report_errors();
}
