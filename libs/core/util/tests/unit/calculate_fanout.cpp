//  Copyright (c) 2026 LSUDOKO
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// calculate_fanout returned without terminating when local_fanout was 1
// (a power of 1 never reaches the required size) or when the next power
// overflowed std::size_t.

#include <hpx/config.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/util.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>

int main()
{
    using hpx::util::calculate_fanout;

    // special cases
    HPX_TEST_EQ(calculate_fanout(0, 0), std::size_t(1));
    HPX_TEST_EQ(calculate_fanout(0, 4), std::size_t(1));
    HPX_TEST_EQ(calculate_fanout(5, 0), std::size_t(1));
    HPX_TEST_EQ(calculate_fanout(1, 1), std::size_t(1));
    HPX_TEST_EQ(calculate_fanout(3, 1), std::size_t(1));
    HPX_TEST_EQ(calculate_fanout(100, 1), std::size_t(1));

    // sizes not larger than local_fanout are returned as they are
    HPX_TEST_EQ(calculate_fanout(2, 2), std::size_t(2));
    HPX_TEST_EQ(calculate_fanout(5, 8), std::size_t(5));

    // otherwise the smallest power of local_fanout that covers the entries
    // left after the first local_fanout ones
    HPX_TEST_EQ(calculate_fanout(3, 2), std::size_t(1));
    HPX_TEST_EQ(calculate_fanout(4, 2), std::size_t(2));
    HPX_TEST_EQ(calculate_fanout(5, 2), std::size_t(4));
    HPX_TEST_EQ(calculate_fanout(13, 3), std::size_t(27));
    HPX_TEST_EQ(calculate_fanout(100, 16), std::size_t(256));

#if SIZE_MAX > 0xffffffffULL
    // a power that would overflow std::size_t saturates
    std::size_t const max = (std::numeric_limits<std::size_t>::max)();
    HPX_TEST_EQ(calculate_fanout(max, std::size_t(1) << 32), max);
#endif

    return hpx::util::report_errors();
}
