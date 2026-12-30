//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// min_element, max_element, and minmax_element compare the elements in place:
// they don't copy elements that are expensive or impossible to copy. Elements
// (or projected values) that exist only as temporaries are kept as values.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// Can't be copied or moved.
struct pinned
{
    pinned() = default;
    pinned(pinned const&) = delete;
    pinned(pinned&&) = delete;
    pinned& operator=(pinned const&) = delete;
    pinned& operator=(pinned&&) = delete;
    ~pinned() = default;

    int key = 0;
};

// Trivially copyable for the type trait, but can only be moved.
struct move_only
{
    move_only() = default;
    move_only(move_only const&) = delete;
    move_only(move_only&&) = default;
    move_only& operator=(move_only const&) = delete;
    move_only& operator=(move_only&&) = default;
    ~move_only() = default;

    int key = 0;
};

// Trivially copyable for the type trait, but can't be moved, not even with its
// copy constructor.
struct copy_only
{
    copy_only() = default;
    copy_only(copy_only const&) = default;
    copy_only(copy_only&&) = delete;
    copy_only& operator=(copy_only const&) = default;
    ~copy_only() = default;

    int key = 0;
};

std::atomic<std::size_t> copies(0);

struct counted
{
    counted() = default;
    counted(counted const& rhs)
      : key(rhs.key)
    {
        ++copies;
    }
    counted& operator=(counted const& rhs)
    {
        key = rhs.key;
        ++copies;
        return *this;
    }
    ~counted() = default;

    int key = 0;
};

struct less_key
{
    template <typename T>
    bool operator()(T const& lhs, T const& rhs) const
    {
        return lhs.key < rhs.key;
    }
};

///////////////////////////////////////////////////////////////////////////////
// The keys repeat, so there are several smallest and largest elements.
int key_of(std::size_t i)
{
    return static_cast<int>((i * 7919 + 13) % 101);
}

std::size_t const sizes[] = {1, 2, 3, 4, 5, 100, 10007};

// Compare with the results of the standard algorithms for the keys.
template <typename Policy, typename Iter, typename F, typename Proj>
void test_calls(Policy const& policy, Iter first, std::vector<int> const& keys,
    F f, Proj proj)
{
    auto const last =
        std::next(first, static_cast<std::ptrdiff_t>(keys.size()));
    auto const min = std::min_element(keys.begin(), keys.end());
    auto const max = std::max_element(keys.begin(), keys.end());
    auto const minmax = std::minmax_element(keys.begin(), keys.end());

    HPX_TEST_EQ(std::distance(first,
                    hpx::ranges::min_element(policy, first, last, f, proj)),
        std::distance(keys.begin(), min));
    HPX_TEST_EQ(std::distance(first,
                    hpx::ranges::max_element(policy, first, last, f, proj)),
        std::distance(keys.begin(), max));

    auto const result =
        hpx::ranges::minmax_element(policy, first, last, f, proj);
    HPX_TEST_EQ(std::distance(first, result.min),
        std::distance(keys.begin(), minmax.first));
    HPX_TEST_EQ(std::distance(first, result.max),
        std::distance(keys.begin(), minmax.second));
}

template <typename Iter, typename F, typename Proj>
void test_policies(Iter first, std::vector<int> const& keys, F f, Proj proj)
{
    test_calls(hpx::execution::seq, first, keys, f, proj);
    test_calls(hpx::execution::par, first, keys, f, proj);
    test_calls(hpx::execution::par_unseq, first, keys, f, proj);
}

std::vector<int> make_keys(std::size_t n)
{
    std::vector<int> keys(n);
    std::generate(keys.begin(), keys.end(),
        [i = std::size_t(0)]() mutable { return key_of(i++); });
    return keys;
}

///////////////////////////////////////////////////////////////////////////////
template <typename T>
void test_in_place()
{
    for (std::size_t const n : sizes)
    {
        std::vector<int> const keys = make_keys(n);
        std::vector<T> values(n);
        std::size_t i = 0;
        for (T& value : values)
            value.key = keys[i++];

        test_policies(values.begin(), keys, less_key{}, hpx::identity_v);
        test_policies(values.begin(), keys, less_key{}, std::identity{});

        // projections to a reference and to a value
        test_policies(values.begin(), keys, std::less<>{}, &T::key);
        test_policies(values.begin(), keys, std::less<>{},
            [](T const& value) { return std::to_string(1000 + value.key); });

        // projection to a value that can only be moved
        test_policies(values.begin(), keys, less_key{}, [](T const& value) {
            move_only result;
            result.key = value.key;
            return result;
        });

        // the element itself, through a projection
        test_policies(values.begin(), keys, less_key{},
            // NOLINTNEXTLINE(bugprone-return-const-ref-from-parameter)
            [](T const& value) -> T const& { return value; });
    }
}

// The elements are created when the iterator is dereferenced.
void test_temporaries()
{
    for (std::size_t const n : sizes)
    {
        std::vector<int> const keys = make_keys(n);
        auto const first = hpx::util::transform_iterator(keys.begin(),
            [](auto it) { return std::string(40, 'x') + char(*it + 1); });

        test_policies(first, keys, std::less<>{}, hpx::identity_v);
        test_policies(first, keys, std::less<>{}, std::identity{});
        test_policies(first, keys, std::less<>{},
            [](std::string const& value) -> std::string const& {
                // NOLINTNEXTLINE(bugprone-return-const-ref-from-parameter)
                return value;
            });
    }
}

// The reference is a proxy, the elements must not be changed.
void test_vector_bool()
{
    for (std::size_t const n : sizes)
    {
        std::vector<int> keys = make_keys(n);
        for (int& key : keys)
            key = key % 3 == 1;

        std::vector<bool> values(keys.begin(), keys.end());
        std::vector<bool> const expected = values;

        test_policies(values.begin(), keys, std::less<>{}, hpx::identity_v);
        test_policies(values.begin(), keys, std::less<>{}, std::identity{});
        HPX_TEST(values == expected);
    }
}

int hpx_main()
{
    test_in_place<pinned>();
    test_in_place<move_only>();
    test_in_place<copy_only>();

    test_in_place<counted>();
    HPX_TEST_EQ(copies.load(), std::size_t(0));

    test_temporaries();
    test_vector_bool();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
