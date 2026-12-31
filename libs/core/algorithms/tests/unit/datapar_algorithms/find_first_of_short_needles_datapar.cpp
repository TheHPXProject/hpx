//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

template <typename Policy, typename T>
void check(Policy policy)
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
}

int hpx_main()
{
    check<decltype(hpx::execution::simd), int>(hpx::execution::simd);
    check<decltype(hpx::execution::par_simd), unsigned>(
        hpx::execution::par_simd);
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
