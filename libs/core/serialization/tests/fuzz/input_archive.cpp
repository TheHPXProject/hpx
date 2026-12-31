//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Feeds arbitrary bytes to input_archive, as a parcel from another locality
// would. The archive may reject malformed input by throwing, but it must never
// read or write out of bounds, which AddressSanitizer turns into a crash.
//
// The archive is followed by the table of chunks a parcelport would hand to it.
// The table is read from the end of the input, so that the fuzzer can change
// its length without moving the archive:
//   1 byte   odd if the zero-copy chunks arrive after the message was loaded
//            (zero-copy receive)
//   1 byte   number of chunks (modulo max_chunks)
//   9 bytes  for each chunk: odd for a zero-copy chunk, and its size
//
// "input_archive_fuzzer --write-seeds <directory>" writes the seed inputs.

#include <hpx/modules/serialization.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

struct message
{
    std::string text;
    std::vector<std::uint64_t> numbers;
    std::vector<bool> flags;
    std::map<std::string, std::vector<double>> table;
    hpx::serialization::serialize_buffer<char> bytes;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & text & numbers & flags & table & bytes;
        // clang-format on
    }
};

using hpx::serialization::chunk_type;
using hpx::serialization::serialization_chunk;

// a small limit lets the fuzzer find the useful lengths sooner
constexpr std::size_t max_chunks = 16;

bool is_zero_copy(serialization_chunk const& chunk)
{
    return chunk.type_ != chunk_type::chunk_type_index;
}

// Returns whether the archive and all of its zero-copy chunks were read.
bool read_message(std::uint8_t const* data, std::size_t size)
{
    auto const read_last = [&](auto value) {
        if (size < sizeof(value))
            throw std::runtime_error("the table of chunks is too short");
        size -= sizeof(value);
        std::memcpy(&value, data + size, sizeof(value));
        return value;
    };

    bool const zero_copy_receive = read_last(std::uint8_t()) % 2 != 0;
    std::size_t const num_chunks = read_last(std::uint8_t()) % max_chunks;

    // no spare capacity: AddressSanitizer has to see reads past the end
    std::vector<serialization_chunk> chunks;
    chunks.reserve(num_chunks);
    std::vector<std::vector<char>> received;
    for (std::size_t i = 0; i != num_chunks; ++i)
    {
        bool const zero_copy = read_last(std::uint8_t()) % 2 != 0;
        std::uint64_t const chunk_size = read_last(std::uint64_t());
        if (!zero_copy)
        {
            chunks.push_back(
                hpx::serialization::create_index_chunk(0, chunk_size));
            continue;
        }

        // the parcelport or the message allocates this memory
        if (chunk_size > 4096)
            throw std::runtime_error("the chunk is too large for this test");

        void* address = nullptr;
        if (!zero_copy_receive)
            address = received.emplace_back(chunk_size, 'x').data();
        chunks.push_back(
            hpx::serialization::create_pointer_chunk(address, chunk_size));
    }

    std::vector<char> buffer(data, data + size);
    hpx::serialization::input_archive archive(buffer, buffer.size(), &chunks);
    if (zero_copy_receive)
    {
        archive.get_extra_data<
            hpx::serialization::detail::allow_zero_copy_receive>();
    }

    message msg;
    msg.serialize(archive, 0);

    // The archive has stored where the message wants the data of its chunks,
    // the parcelport receives it there now.
    bool complete = archive.bytes_read() == buffer.size();
    if (zero_copy_receive)
    {
        for (serialization_chunk& chunk : chunks)
        {
            if (!is_zero_copy(chunk))
                continue;
            if (chunk.data() != nullptr)
                std::memset(chunk.data(), 'x', chunk.size());
            else
                complete = false;
        }
    }
    return complete;
}

void write_seed(std::filesystem::path const& file, message msg,
    std::vector<serialization_chunk>* chunks, bool const zero_copy_receive)
{
    std::vector<char> input;
    {
        // also send small arrays as zero-copy chunks
        hpx::serialization::output_archive archive(
            input, 0U, chunks, nullptr, 16);
        msg.serialize(archive, 0);
    }

    // see read_message, which reads this from the end
    auto const write = [&](auto const value) {
        auto const* const bytes = reinterpret_cast<char const*>(&value);
        input.insert(input.end(), bytes, bytes + sizeof(value));
    };
    std::size_t const num_chunks = chunks != nullptr ? chunks->size() : 0;
    for (std::size_t i = num_chunks; i != 0; --i)
    {
        serialization_chunk const& chunk = (*chunks)[i - 1];
        write(static_cast<std::uint64_t>(chunk.size()));
        write(static_cast<std::uint8_t>(is_zero_copy(chunk)));
    }
    write(static_cast<std::uint8_t>(num_chunks));
    write(static_cast<std::uint8_t>(zero_copy_receive));

    // a seed without zero-copy chunks would not test anything new
    if (chunks != nullptr &&
        (num_chunks >= max_chunks ||
            std::none_of(chunks->begin(), chunks->end(), is_zero_copy)))
        throw std::runtime_error("seed has too many or no zero-copy chunks");

    // a seed that is rejected early would not test anything
    if (!read_message(
            reinterpret_cast<std::uint8_t const*>(input.data()), input.size()))
        throw std::runtime_error("seed was not read completely");

    std::ofstream out(file, std::ios::binary);
    out.write(input.data(), static_cast<std::streamsize>(input.size()));
    out.close();
    if (!out)
        throw std::runtime_error("could not write " + file.string());
}

// Writes the message without chunks, with zero-copy chunks, and with zero-copy
// chunks that arrive after the message was loaded.
void write_all_kinds(std::filesystem::path const& file, message const& msg)
{
    write_seed(file, msg, nullptr, false);
    for (bool const zero_copy_receive : {false, true})
    {
        std::vector<serialization_chunk> chunks;
        write_seed(file.string() + (zero_copy_receive ? "_receive" : "_chunks"),
            msg, &chunks, zero_copy_receive);
    }
}

void write_seeds(std::filesystem::path const& directory)
{
    using buffer_type = hpx::serialization::serialize_buffer<char>;

    std::filesystem::create_directories(directory);

    write_seed(directory / "empty", message(), nullptr, false);
    write_all_kinds(directory / "small",
        {"hpx", {1, 2, 3}, {true, false}, {{"a", {1.5}}},
            buffer_type("xy", 2, buffer_type::copy)});

    std::vector<char> const zeros(64);
    write_all_kinds(directory / "mixed",
        {std::string(40, 'q'),
            {0, (std::numeric_limits<std::uint64_t>::max)(), 64},
            std::vector<bool>(20, true),
            {{"", {}}, {"key", {0.0, -2.0, 1e300}}},
            buffer_type(zeros.data(), zeros.size(), buffer_type::copy)});
}

// Called by libFuzzer once, before it looks at the command line.
extern "C" int LLVMFuzzerInitialize(int* argc, char*** argv)
{
    if (*argc == 3 && std::strcmp((*argv)[1], "--write-seeds") == 0)
    {
        try
        {
            write_seeds((*argv)[2]);
        }
        catch (std::exception const& e)
        {
            std::cerr << e.what() << '\n';
            std::exit(EXIT_FAILURE);
        }
        std::exit(EXIT_SUCCESS);
    }
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(
    std::uint8_t const* data, std::size_t size)
{
    try
    {
        read_message(data, size);
    }
    catch (std::exception const&)
    {
        // rejecting malformed input is the correct answer
    }
    return 0;
}
