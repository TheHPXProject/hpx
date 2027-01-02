//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

template <typename T, typename Policy>
void test_short_needles(Policy policy)
{
    auto const low = (std::numeric_limits<T>::min)();
    auto const high = (std::numeric_limits<T>::max)();
    std::array<T, 5> keys{{high, low, high, T{7}, T{8}}};
    std::vector<T> input(8195, T{1});
    for (std::size_t size : {0, 1, 15, 16, 17, 63, 64, 65, 8193})
    {
        auto first = input.begin() + 1;
        auto last = first + size;
        for (std::size_t pos : {std::size_t{0}, size / 2, size})
        {
            std::fill(first, last, T{1});
            if (pos < size)
                first[pos] = low;
            if (pos + 1 < size)
                first[pos + 1] = high;

            for (std::size_t n = 0; n <= keys.size(); ++n)
            {
                auto end = keys.begin() + n;
                auto expected =
                    std::find_first_of(first, last, keys.begin(), end);
                HPX_TEST(hpx::find_first_of(policy, first, last, keys.begin(),
                             end) == expected);
            }
        }
    }

    std::array<T, 4> const distinct{{T{2}, T{3}, T{4}, T{5}}};
    auto const first = input.begin() + 1;
    for (std::size_t count : {3, 4})
    {
        auto const keys_end = distinct.begin() + count;
        auto const match = distinct[count - 1];

        // Both scans exceed the specialization threshold. Consecutive
        // lengths ensure that at least one ends in a scalar tail,
        // regardless of how many scalar elements precede the first pack.
        for (std::size_t size : {8192, 8193})
        {
            auto const last = first + size;
            std::fill(first, last, T{1});
            first[128] = match;
            HPX_TEST_MSG(hpx::find_first_of(policy, first, last,
                             distinct.begin(), keys_end) == first + 128,
                "last needle is the only match inside a complete pack");

            first[128] = T{1};
            first[size - 1] = match;
            HPX_TEST_MSG(hpx::find_first_of(policy, first, last,
                             distinct.begin(), keys_end) == last - 1,
                "last needle is the only match at the end of the scan");
        }
    }
}

template <typename T>
void test_policies()
{
    namespace ex = hpx::execution;
    auto const chunks = ex::experimental::static_chunk_size(257);
    test_short_needles<T>(ex::seq);
    test_short_needles<T>(ex::par.with(chunks));
    test_short_needles<T>(ex::simd);
    test_short_needles<T>(ex::par_simd.with(chunks));
}

int hpx_main()
{
    test_policies<std::int16_t>();
    test_policies<std::uint16_t>();
    test_policies<std::int32_t>();
    test_policies<std::uint32_t>();
    std::vector<std::string> const words{"cat", "bee", "ant"};
    std::array<std::string, 2> const keys{{"ant", "bee"}};
    HPX_TEST(hpx::find_first_of(hpx::execution::simd, words.begin(),
                 words.end(), keys.begin(), keys.end()) == words.begin() + 1);
    return hpx::finalize();
}

int main(int argc, char** argv)
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
