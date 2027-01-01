//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The elements of random access iterators that aren't contiguous don't follow
// each other in memory: the vectorpack policies can't load or store whole
// packs from their addresses, even if those are aligned. The elements may also
// be accessible through proxies only.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <deque>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

// reads and writes an element
template <typename T>
struct proxy
{
    explicit proxy(T& value)
      : p(&value)
    {
    }
    proxy(proxy const&) = default;
    ~proxy() = default;

    proxy const& operator=(proxy const& rhs) const
    {
        if (this != &rhs)
        {
            *p = *rhs.p;
        }
        return *this;
    }
    proxy const& operator=(T value) const
    {
        *p = value;
        return *this;
    }
    operator T() const
    {
        return *p;
    }

    T* p;
};

// refers to every second element
template <typename T, typename Reference = T&,
    typename Category = std::random_access_iterator_tag>
struct stride_iterator
{
    using iterator_category = Category;
    using value_type = T;
    using difference_type = std::ptrdiff_t;
    using pointer = void;
    using reference = Reference;

    T* p = nullptr;

    Reference operator*() const
    {
        return static_cast<Reference>(*p);
    }
    Reference operator[](difference_type n) const
    {
        return static_cast<Reference>(p[2 * n]);
    }

    stride_iterator& operator+=(difference_type n)
    {
        p += 2 * n;
        return *this;
    }
    stride_iterator& operator-=(difference_type n)
    {
        return *this += -n;
    }
    stride_iterator& operator++()
    {
        return *this += 1;
    }
    stride_iterator& operator--()
    {
        return *this -= 1;
    }
    stride_iterator operator++(int)
    {
        auto result = *this;
        ++*this;
        return result;
    }
    stride_iterator operator--(int)
    {
        auto result = *this;
        --*this;
        return result;
    }

    friend stride_iterator operator+(stride_iterator it, difference_type n)
    {
        return it += n;
    }
    friend stride_iterator operator+(difference_type n, stride_iterator it)
    {
        return it += n;
    }
    friend stride_iterator operator-(stride_iterator it, difference_type n)
    {
        return it -= n;
    }
    friend difference_type operator-(
        stride_iterator const& lhs, stride_iterator const& rhs)
    {
        return (lhs.p - rhs.p) / 2;
    }
    friend auto operator<=>(
        stride_iterator const&, stride_iterator const&) = default;
};

template <typename Container>
Container make_values(std::size_t size, std::size_t seed)
{
    using value_type = typename Container::value_type;

    Container values(size);
    std::generate(values.begin(), values.end(), [&] {
        seed = (seed * 7 + 5) % 31;
        return static_cast<value_type>(seed % 11);
    });
    return values;
}

// Runs an algorithm with the policy and the sequential one on the same
// containers, of which begin gives the first iterator, and compares all
// elements. The containers have extra elements around the ranges.
template <typename Container, typename Begin, typename F, typename Ref>
void test_algorithm(std::size_t size, std::size_t offset, Begin const& begin,
    F const& f, Ref const& ref)
{
    std::size_t const elements = 2 * (size + offset) + 64;

    std::array<Container, 3> values = {{make_values<Container>(elements, 1),
        make_values<Container>(elements, 2),
        make_values<Container>(elements, 3)}};
    auto expected = values;

    auto const run = [&](auto& c, auto const& algorithm) {
        auto const at = [&](std::size_t i) {
            return begin(c[i]) + static_cast<std::ptrdiff_t>(offset);
        };
        return algorithm(
            at(0), at(0) + static_cast<std::ptrdiff_t>(size), at(1), at(2));
    };

    HPX_TEST(run(values, f) == run(expected, ref));
    HPX_TEST(values == expected);
}

template <typename Container, typename ExPolicy, typename Begin>
void test_algorithms(ExPolicy const& policy, Begin const& begin)
{
    using T = typename Container::value_type;

    auto const twice = [](auto const& x) { return x + x; };
    auto const minus = [](auto const& x, auto const& y) { return x - y; };
    auto const increment = [](auto& x) { x = x + x; };

    for (std::size_t const size : {0, 1, 7, 16, 33, 129, 1000, 4099})
    {
        for (std::size_t const offset : {0, 1, 4})
        {
            test_algorithm<Container>(
                size, offset, begin,
                [&](auto first, auto last, auto, auto dest) {
                    return hpx::transform(policy, first, last, dest, twice) -
                        dest;
                },
                [&](auto first, auto last, auto, auto dest) {
                    return std::transform(first, last, dest, twice) - dest;
                });

            test_algorithm<Container>(
                size, offset, begin,
                [&](auto first, auto last, auto first2, auto dest) {
                    return hpx::transform(
                               policy, first, last, first2, dest, minus) -
                        dest;
                },
                [&](auto first, auto last, auto first2, auto dest) {
                    return std::transform(first, last, first2, dest, minus) -
                        dest;
                });

            test_algorithm<Container>(
                size, offset, begin,
                [&](auto first, auto last, auto, auto dest) {
                    return hpx::copy(policy, first, last, dest) - dest;
                },
                [&](auto first, auto last, auto, auto dest) {
                    return std::copy(first, last, dest) - dest;
                });

            test_algorithm<Container>(
                size, offset, begin,
                [&](auto first, auto last, auto first2, auto) {
                    return hpx::transform_reduce(
                        policy, first, last, first2, T(0));
                },
                [&](auto first, auto last, auto first2, auto) {
                    return std::inner_product(first, last, first2, T(0));
                });

            test_algorithm<Container>(
                size, offset, begin,
                [&](auto first, auto last, auto, auto) {
                    hpx::for_each(policy, first, last, increment);
                    return true;
                },
                [&](auto first, auto last, auto, auto) {
                    std::transform(first, last, first, twice);
                    return true;
                });
        }
    }
}

// Contiguous iterators, zipped or not, together with others.
template <typename T, typename ExPolicy>
void test_mixed_iterators(ExPolicy const& policy)
{
    auto const twice = [](auto const& x) { return x + x; };
    auto const minus = [](auto const& x, auto const& y) { return x - y; };
    auto const sum = [](auto const& t) {
        return hpx::get<0>(t) + hpx::get<1>(t);
    };
    auto const both = [](auto const& x) { return hpx::make_tuple(x, x + x); };

    for (std::size_t const size : {0, 1, 7, 33, 1000})
    {
        auto const n = static_cast<std::ptrdiff_t>(size);

        auto const v1 = make_values<std::vector<T>>(size, 1);
        auto const v2 = make_values<std::vector<T>>(size, 2);
        std::deque<T> const d2(v2.begin(), v2.end());

        std::deque<T> dest(size);
        std::vector<T> vdest(size);
        std::vector<T> vdest2(size);
        std::vector<T> expected(size);

        auto const equals_expected = [&](auto const& values) {
            return std::equal(
                values.begin(), values.end(), expected.begin(), expected.end());
        };

        std::transform(v1.begin(), v1.end(), v2.begin(), expected.begin(),
            [](T x, T y) { return static_cast<T>(x + y); });
        hpx::util::zip_iterator const zipped(v1.begin(), v2.begin());
        HPX_TEST(hpx::transform(policy, zipped, zipped + n, dest.begin(),
                     sum) == dest.end());
        HPX_TEST(equals_expected(dest));

        std::transform(v2.begin(), v2.end(), expected.begin(), twice);
        HPX_TEST(hpx::transform(policy, v2.begin(), v2.end(), dest.begin(),
                     twice) == dest.end());
        HPX_TEST(equals_expected(dest));
        HPX_TEST(hpx::transform(policy, d2.begin(), d2.end(), vdest.begin(),
                     twice) == vdest.end());
        HPX_TEST(equals_expected(vdest));

        HPX_TEST(
            hpx::transform(policy, d2.begin(), d2.end(),
                hpx::util::zip_iterator(vdest.begin(), vdest2.begin()),
                both) == hpx::util::zip_iterator(vdest.end(), vdest2.end()));
        HPX_TEST(vdest == v2);
        HPX_TEST(equals_expected(vdest2));

        std::transform(
            v1.begin(), v1.end(), v2.begin(), expected.begin(), minus);
        HPX_TEST(hpx::transform(policy, v1.begin(), v1.end(), d2.begin(),
                     vdest.begin(), minus) == vdest.end());
        HPX_TEST(equals_expected(vdest));
        HPX_TEST(hpx::transform(policy, v1.begin(), v1.end(), v2.begin(),
                     dest.begin(), minus) == dest.end());
        HPX_TEST(equals_expected(dest));

        HPX_TEST(hpx::transform_reduce(
                     policy, v1.begin(), v1.end(), d2.begin(), T(0)) ==
            std::inner_product(v1.begin(), v1.end(), v2.begin(), T(0)));
    }
}

template <typename T, typename ExPolicy>
void test_iterators(ExPolicy const& policy)
{
    test_mixed_iterators<T>(policy);

    test_algorithms<std::deque<T>>(
        policy, [](std::deque<T>& c) { return c.begin(); });
    test_algorithms<std::vector<T>>(
        policy, [](std::vector<T>& c) { return c.rbegin(); });
    test_algorithms<std::vector<T>>(
        policy, [](std::vector<T>& c) { return stride_iterator<T>{c.data()}; });

    test_algorithms<std::vector<T>>(policy, [](std::vector<T>& c) {
        return stride_iterator<T, proxy<T>>{c.data()};
    });
    test_algorithms<std::vector<T>>(policy, [](std::vector<T>& c) {
        return stride_iterator<T, proxy<T>, std::forward_iterator_tag>{
            c.data()};
    });
}

template <typename ExPolicy>
void test_types(ExPolicy const& policy)
{
    test_iterators<int>(policy);
    test_iterators<float>(policy);
    test_iterators<double>(policy);
    test_iterators<signed char>(policy);
}

int hpx_main()
{
    test_types(hpx::execution::simd);
    test_types(hpx::execution::par_simd);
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
