//  Copyright (c) 2026 Arubik
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A call that takes a list-initialized value must reach a customization
// written for the same call: with the projection as the caller passed it, and
// with no projection when the caller passed none.

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace test {

    struct my_range
    {
        int data[4] = {1, 2, 2, 3};

        int* begin()
        {
            return data;
        }
        int* end()
        {
            return data + 4;
        }
    };

    // a projection that a customization takes by lvalue reference only
    struct lvalue_proj
    {
        int operator()(int v) const
        {
            return v;
        }
    };

    template <typename ExPolicy>
    int hpx_invoke(hpx::ranges::count_t, ExPolicy&&, my_range&, int const&)
    {
        return 1001;
    }

    template <typename ExPolicy>
    int hpx_invoke(
        hpx::ranges::count_t, ExPolicy&&, my_range&, int const&, lvalue_proj&)
    {
        return 1002;
    }

    template <typename ExPolicy>
    int hpx_invoke(hpx::ranges::contains_t, ExPolicy&&, my_range&, int const&)
    {
        return 1003;
    }

    template <typename ExPolicy>
    int hpx_invoke(hpx::ranges::contains_t, ExPolicy&&, my_range&, int const&,
        lvalue_proj&)
    {
        return 1004;
    }

    template <typename ExPolicy>
    int hpx_invoke(hpx::ranges::remove_t, ExPolicy&&, my_range&, int const&)
    {
        return 1007;
    }

    template <typename ExPolicy>
    int hpx_invoke(
        hpx::ranges::remove_t, ExPolicy&&, my_range&, int const&, lvalue_proj&)
    {
        return 1008;
    }

    template <typename ExPolicy>
    int hpx_invoke(
        hpx::ranges::remove_copy_t, ExPolicy&&, my_range&, int*, int const&)
    {
        return 1005;
    }

    template <typename ExPolicy>
    int hpx_invoke(hpx::ranges::remove_copy_t, ExPolicy&&, my_range&, int*,
        int const&, lvalue_proj&)
    {
        return 1006;
    }
}    // namespace test

void test_list_initialized_forwarding()
{
    using namespace hpx::execution;

    test::my_range r;
    test::lvalue_proj p;
    int out[4] = {};

    // no projection
    HPX_TEST_EQ(hpx::ranges::count(par, r, {2}), 1001);
    HPX_TEST_EQ(hpx::ranges::contains(par, r, {2}), 1003);
    HPX_TEST_EQ(hpx::ranges::remove(par, r, {2}), 1007);
    HPX_TEST_EQ(hpx::ranges::remove_copy(par, r, out, {2}), 1005);

    // a projection that is an lvalue
    HPX_TEST_EQ(hpx::ranges::count(par, r, {2}, p), 1002);
    HPX_TEST_EQ(hpx::ranges::contains(par, r, {2}, p), 1004);
    HPX_TEST_EQ(hpx::ranges::remove(par, r, {2}, p), 1008);
    HPX_TEST_EQ(hpx::ranges::remove_copy(par, r, out, {2}, p), 1006);

    // the same with a value that is not list-initialized
    HPX_TEST_EQ(hpx::ranges::count(par, r, 2), 1001);
    HPX_TEST_EQ(hpx::ranges::count(par, r, 2, p), 1002);
}

// an empty braced projection still means the default one
void test_list_initialized_default_projection()
{
    using namespace hpx::execution;

    std::vector<int> v{1, 2, 2, 3};
    std::vector<int> out(v.size());

    HPX_TEST_EQ(hpx::ranges::count(par, v, {2}, {}), std::ptrdiff_t(2));
    HPX_TEST(hpx::ranges::contains(par, v, {2}, {}));
    HPX_TEST(hpx::ranges::contains(par, v.begin(), v.end(), {2}, {}));
    std::vector<int> w{1, 2, 2, 3};
    auto removed = hpx::ranges::remove(par, w, {2}, {});
    HPX_TEST(removed.begin() == w.begin() + 2);

    // the value type of std::vector<bool> is bool, not its proxy reference
    std::vector<bool> b{true, false, true};
    auto removed_bool = hpx::ranges::remove(seq, b, {true});
    HPX_TEST(removed_bool.begin() == b.begin() + 1);
    HPX_TEST(!b[0]);
    auto res = hpx::ranges::remove_copy(par, v, out.begin(), {2}, {});
    HPX_TEST(res.out == out.begin() + 2);
}

int hpx_main()
{
    test_list_initialized_forwarding();
    test_list_initialized_default_projection();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // By default this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
