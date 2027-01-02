//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A bool in a message is one byte, which may hold more than 0 or 1 if the
// message is malformed. Loading it must throw, not create an invalid bool.

#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <vector>

std::vector<char> save(bool const value)
{
    std::vector<char> buffer;
    hpx::serialization::output_archive archive(buffer);
    archive << value;
    return buffer;
}

bool load(std::vector<char>& buffer)
{
    hpx::serialization::input_archive archive(buffer, buffer.size());
    bool value = false;
    archive >> value;
    return value;
}

int main()
{
    std::vector<char> yes = save(true);
    std::vector<char> no = save(false);
    HPX_TEST(load(yes));
    HPX_TEST(!load(no));

    // the value is the last byte
    yes.back() = 2;
    bool caught = false;
    try
    {
        load(yes);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::serialization_error;
    }
    HPX_TEST(caught);

    return hpx::util::report_errors();
}
