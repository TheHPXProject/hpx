//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Feeds arbitrary bytes to input_archive, as a parcel from another locality
// would. The archive may reject malformed input by throwing, but it must never
// read or write out of bounds, which AddressSanitizer turns into a crash.
//
// "input_archive_fuzzer --write-seeds <directory>" writes the seed inputs.

#include <hpx/modules/serialization.hpp>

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

// Returns the number of bytes the archive has read.
std::size_t read_message(std::vector<char>& buffer)
{
    hpx::serialization::input_archive archive(buffer, buffer.size());
    message msg;
    msg.serialize(archive, 0);
    return archive.bytes_read();
}

void write_seed(std::filesystem::path const& file, message msg)
{
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive archive(buffer);
        msg.serialize(archive, 0);
    }

    // a seed that is rejected early would not test anything
    if (read_message(buffer) != buffer.size())
        throw std::runtime_error("seed was not read completely");

    std::ofstream out(file, std::ios::binary);
    out.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    out.close();
    if (!out)
        throw std::runtime_error("could not write " + file.string());
}

void write_seeds(std::filesystem::path const& directory)
{
    using buffer_type = hpx::serialization::serialize_buffer<char>;

    std::filesystem::create_directories(directory);

    write_seed(directory / "empty", message());
    write_seed(directory / "small",
        {"hpx", {1, 2, 3}, {true, false}, {{"a", {1.5}}},
            buffer_type("xy", 2, buffer_type::copy)});

    std::vector<char> const zeros(64);
    write_seed(directory / "mixed",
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
    std::vector<char> buffer(data, data + size);
    try
    {
        read_message(buffer);
    }
    catch (std::exception const&)
    {
        // rejecting malformed input is the correct answer
    }
    return 0;
}
