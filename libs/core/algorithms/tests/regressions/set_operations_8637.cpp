//  Copyright (c) 2026 udaykiriti
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// #8637: the sequential parts of the set operations and of includes bound the
// result of applying the projections to *first1 and *first2 to references. For
// iterators that return temporaries, the identity projection returns a
// reference to the temporary, which was destroyed before it was compared.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <vector>

// Reading a destroyed instance yields -1 instead of the original value. The
// member is volatile to keep the compiler from removing the store.
struct temporary
{
    explicit temporary(int v) noexcept
      : value(v)
    {
    }

    temporary(temporary const& rhs) noexcept
      : value(rhs.value)
    {
    }

    temporary& operator=(temporary const& rhs) noexcept
    {
        int const v = rhs.value;
        value = v;
        return *this;
    }

    ~temporary()
    {
        value = -1;
    }

    operator int() const noexcept
    {
        return value;
    }

    int volatile value;
};

struct make_temporary
{
    template <typename Iterator>
    temporary operator()(Iterator const& it) const noexcept
    {
        return temporary(*it);
    }
};

template <typename ExPolicy>
void test_set_operations(
    ExPolicy&& policy, std::vector<int> const& a, std::vector<int> const& b)
{
    auto const make = [](auto it) {
        return hpx::util::transform_iterator(it, make_temporary{});
    };

    auto const test = [&](auto const& std_op, auto const& hpx_op) {
        std::vector<int> expected(a.size() + b.size());
        std::vector<int> result(a.size() + b.size());

        expected.erase(
            std_op(a.begin(), a.end(), b.begin(), b.end(), expected.begin()),
            expected.end());
        result.erase(hpx_op(policy, make(a.begin()), make(a.end()),
                         make(b.begin()), make(b.end()), result.begin()),
            result.end());

        HPX_TEST(result == expected);
    };

    test([](auto... args) { return std::set_difference(args...); },
        hpx::set_difference);
    test([](auto... args) { return std::set_intersection(args...); },
        hpx::set_intersection);
    test([](auto... args) { return std::set_symmetric_difference(args...); },
        hpx::set_symmetric_difference);
    test([](auto... args) { return std::set_union(args...); }, hpx::set_union);

    HPX_TEST_EQ(hpx::includes(policy, make(a.begin()), make(a.end()),
                    make(b.begin()), make(b.end())),
        std::includes(a.begin(), a.end(), b.begin(), b.end()));
}

int hpx_main()
{
    std::vector<int> a, odd, multiples;
    for (int i = 0; i != 100; ++i)
    {
        a.push_back(i);
        odd.push_back(2 * i + 1);
        if (i % 3 == 0)
            multiples.push_back(i);
    }

    auto const test = [&](auto const& policy) {
        test_set_operations(policy, a, odd);
        test_set_operations(policy, odd, a);
        test_set_operations(policy, a, multiples);    // includes is true
    };

    test(hpx::execution::seq);
    test(hpx::execution::par);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
