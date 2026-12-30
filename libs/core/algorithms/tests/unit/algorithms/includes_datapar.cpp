//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <algorithm>
#include <deque>
#include <limits>
#include <numeric>
#include <span>
#include <vector>

template <typename Policy, typename R1, typename R2,
    typename Comp = std::less<>, typename Proj = std::identity>
void check_includes(Policy policy, R1 const& left, R2 const& right,
    Comp comp = {}, Proj proj = {})
{
    HPX_TEST_EQ(hpx::ranges::includes(policy, left, right, comp, proj, proj),
        std::ranges::includes(left, right, comp, proj, proj));
}

template <typename Policy>
void test_includes(Policy policy)
{
    using values = std::vector<int>;
    check_includes(policy, values{}, values{});
    check_includes(policy, values{1}, values{});
    check_includes(policy, values{}, values{1});
    check_includes(policy, values{1, 2, 3}, values{1, 3});
    check_includes(policy, values{1, 3}, values{2});
    check_includes(policy, values{8, 3, 2}, values{8, 2}, std::greater<>{});
    check_includes(policy, values{1, 2, 5}, values{3, 4}, std::less<>{},
        [](int x) { return x / 2; });
    check_includes(policy, std::deque<int>{1, 2, 5}, values{2, 5});
    check_includes(policy, values{1, 2}, std::vector<long>{2});

    values left(8193);
    std::iota(left.begin(), left.end(), -5);
    std::span<int const> misaligned(left.data() + 1, left.size() - 1);
    check_includes(policy, misaligned, values{1, 31, 64, 4196});
    check_includes(policy, misaligned, values{1, 31, 64, 9000});

    left.assign(8193, 5);
    values right(8192, 5);
    left.front() = right.front() = (std::numeric_limits<int>::min)();
    left.back() = right.back() = (std::numeric_limits<int>::max)();
    check_includes(policy, left, right);
    right.insert(right.begin() + 1, 3, 5);
    check_includes(policy, left, right);

    for (int i = 0; i != 8193; ++i)
        left[i] = i / 257;
    right.assign(left.begin() + 3, left.end() - 7);
    check_includes(policy, left, right);
    right.insert(right.begin() + 900, 1, right[900]);
    check_includes(policy, left, right);
}

int hpx_main()
{
    test_includes(hpx::execution::simd);
    test_includes(hpx::execution::par_simd);
    return hpx::finalize();
}

int main(int argc, char** argv)
{
    hpx::init_params params;
    params.cfg = {"hpx.os_threads=4"};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
    return hpx::util::report_errors();
}
#else
int main() {}
#endif
