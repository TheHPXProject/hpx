//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// lexicographical_compare, is_heap and is_heap_until with all policies for
// elements of type std::uint8_t (see order_kernel_datapar_tests.hpp)

#include "order_kernel_datapar_tests.hpp"

#include <cstddef>
#include <cstdint>

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    for (std::size_t size : {std::size_t(0), std::size_t(1), std::size_t(37),
             std::size_t(1000), std::size_t(100003)})
    {
        test_algorithms_all<std::uint8_t>(size);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
