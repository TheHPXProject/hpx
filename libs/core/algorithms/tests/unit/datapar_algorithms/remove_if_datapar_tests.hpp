//  Copyright (c) 2026 Bhoomish Gupta
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::remove_if with the datapar kernels: the vectorpack policies and the
// others, element types of several widths, predicates the kernels call with
// packs and others, unaligned ranges, contiguous, random access and forward
// iterators, and ranges with no, some and all elements removed
//
// The test functions, shared by remove_if_datapar and its siblings: each
// executable tests two element types, as the memory of compiling them grows
// with the number of policies and types.

#pragma once

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

#include "../algorithms/test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
inline unsigned int seed = static_cast<unsigned int>(std::time(nullptr));

// contiguous_tag: the iterators of the vector (contiguous, the kernels take
// them), test_iterator with the category of the tag otherwise
struct contiguous_tag
{
};

template <typename IteratorTag, typename Iter>
auto make_iterator(Iter it)
{
    if constexpr (std::is_same_v<IteratorTag, contiguous_tag>)
    {
        return it;
    }
    else
    {
        return test::test_iterator<Iter, IteratorTag>(it);
    }
}

template <typename IteratorTag, typename Iter>
auto base_iterator(Iter it)
{
    if constexpr (std::is_same_v<IteratorTag, contiguous_tag>)
    {
        return it;
    }
    else
    {
        return it.base();
    }
}

// values 0 to max_value
template <typename T>
std::vector<T> random_values(std::size_t size, int max_value)
{
    std::mt19937 gen(seed);
    std::uniform_int_distribution<int> dist(0, max_value);

    std::vector<T> c(size);
    std::generate(
        c.begin(), c.end(), [&] { return static_cast<T>(dist(gen)); });
    return c;
}

// a predicate the kernels call with elements only, with a member that
// changes (the copies per part of the parallel algorithm keep it working)
struct counting_equal_to_two
{
    std::size_t calls = 0;

    template <typename T>
    bool operator()(T const& value)
    {
        ++calls;
        return value == T(2);
    }
};

struct negate_projection
{
    template <typename T>
    T operator()(T const& value) const
    {
        return -value;
    }
};

// a predicate for elements and packs that counts its calls
template <typename T>
struct counted_equal_to_two
{
    std::size_t* calls;

    template <typename V>
    auto operator()(V const& value) const
    {
        ++*calls;
        return value == V(T(2));
    }
};

template <typename Iter>
struct sized_end
{
    Iter end;

    friend bool operator==(Iter it, sized_end sent)
    {
        return it == sent.end;
    }

    friend std::iter_difference_t<Iter> operator-(sized_end sent, Iter it)
    {
        return sent.end - it;
    }

    friend std::iter_difference_t<Iter> operator-(Iter it, sized_end sent)
    {
        return it - sent.end;
    }
};

// a projection that takes the elements as non-const references (as the
// iterator gives them) and packs as they are loaded, but no const element
struct non_const_projection
{
    template <typename U>
        requires(!std::is_const_v<U> ||
            hpx::parallel::traits::is_vector_pack_v<std::remove_const_t<U>>)
    std::remove_const_t<U> operator()(U& value) const
    {
        return value;
    }
};

std::vector<std::size_t> const sizes = {0, 1, 3, 37, 1003, 100003};

// the remaining elements are compared with those of std::remove_if, the
// returned iterator with its end
template <typename T, typename IteratorTag, typename ExPolicy, typename Pred,
    typename Proj, typename Reference>
void test_remove_if(ExPolicy const& policy, int max_value, Pred pred,
    Proj const& proj, Reference const& reference)
{
    for (std::size_t const size : sizes)
    {
        for (std::size_t offset = 0; offset != 3; ++offset)
        {
            std::vector<T> c = random_values<T>(size + offset, max_value);
            std::vector<T> expected = c;
            auto const expected_end = std::remove_if(
                expected.begin() + offset, expected.end(), reference);

            // (hpx::remove_if has no projection, hpx::ranges::remove_if
            // returns the range of the elements removed)
            auto result = [&] {
                auto const first =
                    make_iterator<IteratorTag>(c.begin() + offset);
                auto const last = make_iterator<IteratorTag>(c.end());
                if constexpr (std::is_same_v<Proj, hpx::identity>)
                {
                    return hpx::remove_if(policy, first, last, pred);
                }
                else if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
                {
                    return hpx::ranges::remove_if(
                        policy, first, last, pred, proj)
                        .then([](auto f) { return f.get().begin(); });
                }
                else
                {
                    return hpx::ranges::remove_if(
                        policy, first, last, pred, proj)
                        .begin();
                }
            }();
            if constexpr (hpx::traits::is_future_v<decltype(result)>)
            {
                auto const end = base_iterator<IteratorTag>(result.get());
                HPX_TEST(end - c.begin() == expected_end - expected.begin());
            }
            else
            {
                auto const end = base_iterator<IteratorTag>(result);
                HPX_TEST(end - c.begin() == expected_end - expected.begin());
            }
            HPX_TEST(std::equal(expected.begin(), expected_end, c.begin()));
        }
    }
}

template <typename T, typename IteratorTag, typename ExPolicy>
void test_remove_if(ExPolicy const& policy)
{
    auto const is_two = [](T const& value) { return value == T(2); };

    // a comparison bound to a value, some elements removed, none, all
    auto const bound = hpx::bind_back(std::equal_to<>(), T(2));
    test_remove_if<T, IteratorTag>(policy, 3, bound, hpx::identity{}, is_two);
    test_remove_if<T, IteratorTag>(policy, 1, bound, hpx::identity{}, is_two);
    test_remove_if<T, IteratorTag>(policy, 0,
        hpx::bind_back(std::equal_to<>(), T(0)), hpx::identity{},
        [](T const& value) { return value == T(0); });

    // a predicate marked as taking packs, one that takes elements only, a
    // projection
    test_remove_if<T, IteratorTag>(policy, 3,
        hpx::simd_safe([](auto const& value) {
            // (a pack is made from its value type only, std::simd allows
            // only conversions that preserve the value)
            return value == std::remove_cvref_t<decltype(value)>(T(2));
        }),
        hpx::identity{}, is_two);
    test_remove_if<T, IteratorTag>(
        policy, 3, counting_equal_to_two{}, hpx::identity{}, is_two);
    if constexpr (std::is_signed_v<T>)
    {
        test_remove_if<T, IteratorTag>(policy, 3,
            hpx::bind_back(std::equal_to<>(), T(-2)), negate_projection{},
            is_two);
    }
}

// the whole-range kernel calls the predicate once for each pack and each
// element of the tail, the element-wise loop once for each element
template <typename T>
void test_remove_if_calls()
{
    using policy = hpx::execution::simd_policy;
    using iterator = typename std::vector<T>::iterator;
    using pack = hpx::parallel::detail::datapar_remove_pack_t<policy, iterator>;
    constexpr bool kernel =
        hpx::parallel::detail::datapar_remove_if_applies<policy, iterator,
            counted_equal_to_two<T>, hpx::identity>();

    for (std::size_t const size : sizes)
    {
        std::vector<T> c = random_values<T>(size, 3);
        std::vector<T> c_sized = c;
        std::vector<T> expected = c;
        auto const expected_end = std::remove_if(expected.begin(),
            expected.end(), [](T const& value) { return value == T(2); });

        std::size_t calls = 0;
        auto const end = hpx::remove_if(hpx::execution::simd, c.begin(),
            c.end(), counted_equal_to_two<T>{&calls});
        HPX_TEST(end - c.begin() == expected_end - expected.begin());
        HPX_TEST(std::equal(expected.begin(), expected_end, c.begin()));

        std::size_t sized_calls = 0;
        auto const sized_result = hpx::ranges::remove_if(hpx::execution::simd,
            c_sized.begin(), sized_end<iterator>{c_sized.end()},
            counted_equal_to_two<T>{&sized_calls});
        HPX_TEST(sized_result.begin() - c_sized.begin() ==
            expected_end - expected.begin());
        HPX_TEST(sized_result.end() == c_sized.end());
        HPX_TEST(std::equal(expected.begin(), expected_end, c_sized.begin()));

        if constexpr (kernel)
        {
            constexpr std::size_t lanes =
                hpx::parallel::traits::vector_pack_size_v<pack>;
            HPX_TEST_EQ(calls, size / lanes + size % lanes);
            HPX_TEST_EQ(sized_calls, size / lanes + size % lanes);
        }
        else
        {
            HPX_TEST_EQ(calls, size);
            HPX_TEST_EQ(sized_calls, size);
        }
    }
}

template <typename T, typename IteratorTag>
void test_remove_if()
{
    using namespace hpx::execution;

    // a projection taking non-const references, in the kernels' scalar
    // tails as well
    auto const is_two = [](T const& value) { return value == T(2); };
    test_remove_if<T, IteratorTag>(simd, 3,
        hpx::bind_back(std::equal_to<>(), T(2)), non_const_projection{},
        is_two);
    test_remove_if<T, IteratorTag>(par_simd, 3,
        hpx::bind_back(std::equal_to<>(), T(2)), non_const_projection{},
        is_two);

    test_remove_if<T, IteratorTag>(seq);
    test_remove_if<T, IteratorTag>(par);
    test_remove_if<T, IteratorTag>(simd);
    test_remove_if<T, IteratorTag>(par_simd);

    test_remove_if<T, IteratorTag>(par(task));
    test_remove_if<T, IteratorTag>(simd(task));
    test_remove_if<T, IteratorTag>(par_simd(task));

    test_remove_if<T, IteratorTag>(par_fixed_size_simd<2>);
}

template <typename T>
void test_remove_if()
{
    test_remove_if_calls<T>();
    test_remove_if<T, contiguous_tag>();
    test_remove_if<T, std::random_access_iterator_tag>();
    test_remove_if<T, std::forward_iterator_tag>();
}

// the vectorpack policies take the kernels for contiguous ranges of the value
// types the backends put into packs of more than one lane (a backend selected
// explicitly may have packs of one lane, std::experimental::simd on RISC-V)
using remove_int_pack = hpx::parallel::detail::datapar_remove_pack_t<
    hpx::execution::par_simd_policy, std::vector<int>::iterator>;
static_assert(hpx::parallel::detail::datapar_remove_if_applies<
                  hpx::execution::par_simd_policy, std::vector<int>::iterator,
                  hpx::parallel::detail::compare_to<int>, hpx::identity>() ==
    (hpx::parallel::traits::vector_pack_size_v<remove_int_pack> > 1));
static_assert(!hpx::parallel::detail::datapar_remove_if_applies<
    hpx::execution::par_simd_policy,
    test::test_iterator<std::vector<int>::iterator,
        std::random_access_iterator_tag>,
    hpx::parallel::detail::compare_to<int>, hpx::identity>());
