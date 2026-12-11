//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// lexicographical_compare, is_heap and is_heap_until called with the policies
// other than the vectorpack ones run the datapar kernels with to_simd(policy)
// where the result can't differ from the scalar algorithm (comparators known
// to order with < or >, see datapar_order_range). Check which calls do, and
// the results of the algorithms against std::lexicographical_compare,
// std::is_heap and std::is_heap_until. (With the emulation, these policies
// keep the scalar loops.)
//
// This test checks the positions of the results and the floating point
// values; order_kernel_datapar_<type> check the algorithms per element type.

#include "order_kernel_datapar_tests.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    using namespace hpx::execution;

    test_compare_positions<sequenced_policy const&, int>(seq);
    test_compare_positions<sequenced_policy const&, std::uint8_t>(seq);
    test_compare_positions<sequenced_policy const&, std::int64_t>(seq);
    test_compare_positions<sequenced_policy const&, double>(seq);
    test_compare_positions<parallel_policy const&, int>(par);
    test_compare_positions<simd_policy const&, int>(simd);

    test_heap_positions<sequenced_policy const&, int>(seq, std::less<>());
    test_heap_positions<sequenced_policy const&, int>(seq, std::greater<>());
    test_heap_positions<sequenced_policy const&, std::uint8_t>(
        seq, std::less<std::uint8_t>());
    test_heap_positions<sequenced_policy const&, std::int64_t>(
        seq, std::ranges::less());
    test_heap_positions<sequenced_policy const&, double>(seq, std::less<>());
    test_heap_positions<parallel_policy const&, int>(par, std::less<>());
    test_heap_positions<simd_policy const&, int>(simd, std::less<int>());

    test_floating_point<sequenced_policy const&, float>(seq);
    test_floating_point<sequenced_policy const&, double>(seq);
    test_floating_point<parallel_policy const&, double>(par);
    test_floating_point<simd_policy const&, double>(simd);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
