//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The algorithms that reorder a range only need elements that can be moved, and
// work with iterators whose proxies convert to an element only as rvalues.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <compare>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct move_only
{
    move_only() = default;
    explicit move_only(int v)
      : value(std::make_unique<int>(v))
    {
    }

    int get() const
    {
        return value ? *value : -1;
    }

    friend bool operator==(move_only const& lhs, move_only const& rhs)
    {
        return lhs.get() == rhs.get();
    }

    friend auto operator<=>(move_only const& lhs, move_only const& rhs)
    {
        return lhs.get() <=> rhs.get();
    }

    std::unique_ptr<int> value;
};

std::vector<move_only> make_elements(std::size_t size)
{
    std::vector<move_only> result;
    result.reserve(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        result.emplace_back(static_cast<int>(i * 7919 % 10007));
    }
    return result;
}

template <typename ExPolicy>
void test_move_only(ExPolicy const& policy, std::size_t size)
{
    std::vector<move_only> sorted = make_elements(size);
    std::sort(sorted.begin(), sorted.end());

    // the result of an algorithm that keeps all elements
    auto const test_elements = [&](std::vector<move_only>& c) {
        std::sort(c.begin(), c.end());
        HPX_TEST(c == sorted);
    };

    {
        auto c = make_elements(size);
        hpx::make_heap(policy, c.begin(), c.end());
        HPX_TEST(std::is_heap(c.begin(), c.end()));
        test_elements(c);
    }
    {
        auto c = make_elements(size);
        hpx::make_heap(policy, c.begin(), c.end(), std::greater<>{});
        HPX_TEST(std::is_heap(c.begin(), c.end(), std::greater<>{}));
        test_elements(c);
    }

    auto const odd = [](move_only const& v) { return v.get() % 2 != 0; };
    {
        auto c = make_elements(size);
        auto const mid = hpx::partition(policy, c.begin(), c.end(), odd);
        HPX_TEST(std::all_of(c.begin(), mid, odd));
        HPX_TEST(std::none_of(mid, c.end(), odd));
        test_elements(c);
    }
    {
        auto c = make_elements(size);
        auto expected = make_elements(size);
        hpx::stable_partition(policy, c.begin(), c.end(), odd);
        std::stable_partition(expected.begin(), expected.end(), odd);
        HPX_TEST(c == expected);
    }
    {
        auto c = make_elements(size);
        hpx::sort(policy, c.begin(), c.end());
        HPX_TEST(c == sorted);
    }

    for (std::size_t const pos : {std::size_t(0), size / 3, size - 1})
    {
        auto const n = static_cast<std::ptrdiff_t>(pos);
        {
            auto c = make_elements(size);
            hpx::partial_sort(policy, c.begin(), c.begin() + n, c.end());
            HPX_TEST(std::equal(c.begin(), c.begin() + n, sorted.begin()));
            test_elements(c);
        }
        {
            auto c = make_elements(size);
            hpx::nth_element(policy, c.begin(), c.begin() + n, c.end());
            HPX_TEST(c[pos] == sorted[pos]);
            HPX_TEST(std::none_of(c.begin(), c.begin() + n,
                [&](move_only const& v) { return c[pos] < v; }));
            HPX_TEST(std::none_of(c.begin() + n, c.end(),
                [&](move_only const& v) { return v < c[pos]; }));
            test_elements(c);
        }
    }
}

// An iterator to strings that returns proxies.
struct proxy_iterator
{
    struct reference
    {
        explicit reference(std::string* p) noexcept
          : p(p)
        {
        }
        reference(reference const&) = default;
        ~reference() = default;

        // (assigns the element)
        reference& operator=(reference const& rhs)
        {
            if (this != &rhs)
            {
                *p = *rhs.p;
            }
            return *this;
        }
        operator std::string() &&
        {
            return *p;
        }
        reference const& operator=(std::string value) const
        {
            *p = std::move(value);
            return *this;
        }
        friend void swap(reference lhs, reference rhs) noexcept
        {
            std::swap(*lhs.p, *rhs.p);
        }

        std::string* p;
    };

    using iterator_category = std::random_access_iterator_tag;
    using value_type = std::string;
    using difference_type = std::ptrdiff_t;
    using pointer = void;

    reference operator*() const
    {
        return reference(p);
    }
    reference operator[](difference_type n) const
    {
        return reference(p + n);
    }

    proxy_iterator& operator++()
    {
        ++p;
        return *this;
    }
    proxy_iterator operator++(int)
    {
        return {p++};
    }
    proxy_iterator& operator--()
    {
        --p;
        return *this;
    }
    proxy_iterator operator--(int)
    {
        return {p--};
    }
    proxy_iterator& operator+=(difference_type n)
    {
        p += n;
        return *this;
    }
    proxy_iterator& operator-=(difference_type n)
    {
        p -= n;
        return *this;
    }

    friend proxy_iterator operator+(proxy_iterator it, difference_type n)
    {
        return {it.p + n};
    }
    friend proxy_iterator operator+(difference_type n, proxy_iterator it)
    {
        return {it.p + n};
    }
    friend proxy_iterator operator-(proxy_iterator it, difference_type n)
    {
        return {it.p - n};
    }
    friend difference_type operator-(proxy_iterator lhs, proxy_iterator rhs)
    {
        return lhs.p - rhs.p;
    }

    friend bool operator==(proxy_iterator, proxy_iterator) = default;
    friend auto operator<=>(proxy_iterator, proxy_iterator) = default;

    std::string* p = nullptr;
};

static_assert(std::random_access_iterator<proxy_iterator>);

template <typename ExPolicy>
void test_proxies(ExPolicy const& policy, std::size_t size)
{
    std::vector<std::string> elements(size);
    std::generate(elements.begin(), elements.end(), [i = 0]() mutable {
        return std::to_string(i++ * std::size_t(7919) % 10007);
    });
    std::vector<std::string> sorted = elements;
    std::sort(sorted.begin(), sorted.end());

    auto const less = [](std::string const& lhs, std::string const& rhs) {
        return lhs < rhs;
    };
    auto const n = static_cast<std::ptrdiff_t>(size / 3);
    // (the parallel partial_sort uses sort, which passes the proxies on as
    // lvalues)
    if constexpr (!hpx::is_parallel_execution_policy_v<ExPolicy>)
    {
        auto c = elements;
        proxy_iterator const first{c.data()};
        hpx::partial_sort(policy, first, first + n,
            first + static_cast<std::ptrdiff_t>(size), less);
        HPX_TEST(std::equal(c.begin(), c.begin() + n, sorted.begin()));
        std::sort(c.begin(), c.end());
        HPX_TEST(c == sorted);
    }
    {
        auto c = elements;
        proxy_iterator const first{c.data()};
        hpx::nth_element(policy, first, first + n,
            first + static_cast<std::ptrdiff_t>(size), less);
        HPX_TEST(c[size / 3] == sorted[size / 3]);
        std::sort(c.begin(), c.end());
        HPX_TEST(c == sorted);
    }
}

int hpx_main()
{
    // (short ranges, and one the parallel algorithms partition)
    std::vector<std::size_t> const sizes = {1, 2, 23, 1000, 100007};
    for (std::size_t const size : sizes)
    {
        test_move_only(hpx::execution::seq, size);
        test_move_only(hpx::execution::par, size);
        test_move_only(hpx::execution::par_unseq, size);

        test_proxies(hpx::execution::seq, size);
        test_proxies(hpx::execution::par, size);
    }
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
