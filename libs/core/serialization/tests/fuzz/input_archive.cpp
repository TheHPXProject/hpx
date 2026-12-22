//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Feeds arbitrary bytes to input_archive, as a parcel from another locality
// would. The archive may reject malformed input by throwing, but it must never
// read or write out of bounds, which AddressSanitizer turns into a crash.

#include <hpx/modules/serialization.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(
    std::uint8_t const* data, std::size_t size)
{
    std::vector<char> buffer(data, data + size);
    try
    {
        hpx::serialization::input_archive archive(buffer, buffer.size());

        std::string text;
        std::vector<std::uint64_t> numbers;
        std::map<std::string, std::vector<double>> table;
        hpx::serialization::serialize_buffer<char> bytes;
        archive >> text >> numbers >> table >> bytes;
    }
    catch (std::exception const&)
    {
        // rejecting malformed input is the correct answer
    }
    return 0;
}
