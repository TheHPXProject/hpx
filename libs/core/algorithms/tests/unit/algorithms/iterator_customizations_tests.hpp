//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Iterators may provide their own iter_move and iter_swap. The algorithms that
// move or swap elements have to use them, also where they could move the
// elements faster otherwise (memmove, loops over the references).

#pragma once

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/memory.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <compare>
#include <concepts>
#include <cstddef>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>

namespace customizations {

    // the number of calls of iter_move and iter_swap
    inline std::atomic<std::size_t> calls(0);

    // the number of elements of the range moved by anything else
    inline std::atomic<std::size_t> bypassed(0);

    // Knows how it's moved: iter_move marks the element. (Not a thread_local
    // variable, the HPX threads may continue on another thread.)
    struct tracked
    {
        tracked() = default;
        explicit tracked(int v) noexcept
          : value(v)
        {
        }

        tracked(tracked const&) = default;
        tracked& operator=(tracked const&) = default;

        tracked(tracked&& rhs) noexcept
          : value(rhs.value)
        {
            moved_from(rhs);
        }
        tracked& operator=(tracked&& rhs) noexcept
        {
            moved_from(rhs);
            value = rhs.value;
            return *this;
        }

        ~tracked() = default;

        static void moved_from(tracked& rhs) noexcept
        {
            // (the algorithms may move their temporary elements as they like)
            bool const in_range = !std::less<>{}(&rhs, range_begin) &&
                std::less<>{}(&rhs, range_end);
            if (in_range && !rhs.from_iter_move)
            {
                ++bypassed;
            }
            rhs.from_iter_move = false;
        }

        friend bool operator==(tracked const& lhs, tracked const& rhs)
        {
            return lhs.value == rhs.value;
        }
        friend auto operator<=>(tracked const& lhs, tracked const& rhs)
        {
            return lhs.value <=> rhs.value;
        }

        int value = 0;
        bool from_iter_move = false;

        static inline tracked const* range_begin = nullptr;
        static inline tracked const* range_end = nullptr;
    };

    inline int value_of(tracked const& t)
    {
        return t.value;
    }
    inline int value_of(int const t)
    {
        return t;
    }

    template <typename T, typename Tag>
    struct iterator
    {
        using iterator_concept = Tag;
        using iterator_category = std::conditional_t<
            std::derived_from<Tag, std::random_access_iterator_tag>,
            std::random_access_iterator_tag, Tag>;
        using value_type = T;
        using element_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = T*;
        using reference = T&;

        reference operator*() const
        {
            return *p;
        }
        pointer operator->() const
        {
            return p;
        }
        reference operator[](difference_type n) const
        {
            return p[n];
        }

        iterator& operator++()
        {
            ++p;
            return *this;
        }
        iterator operator++(int)
        {
            return iterator{p++};
        }
        iterator& operator--()
        {
            --p;
            return *this;
        }
        iterator operator--(int)
        {
            return iterator{p--};
        }
        iterator& operator+=(difference_type n)
        {
            p += n;
            return *this;
        }
        iterator& operator-=(difference_type n)
        {
            p -= n;
            return *this;
        }

        friend iterator operator+(iterator it, difference_type n)
        {
            return iterator{it.p + n};
        }
        friend iterator operator+(difference_type n, iterator it)
        {
            return iterator{it.p + n};
        }
        friend iterator operator-(iterator it, difference_type n)
        {
            return iterator{it.p - n};
        }
        friend difference_type operator-(iterator lhs, iterator rhs)
        {
            return lhs.p - rhs.p;
        }

        friend bool operator==(iterator, iterator) = default;
        friend auto operator<=>(iterator, iterator) = default;

        friend T&& iter_move(iterator const& it) noexcept
        {
            ++calls;
            if constexpr (std::is_same_v<T, tracked>)
            {
                it.p->from_iter_move = true;
            }
            return std::move(*it.p);
        }
        // (takes lvalues only: is not found for iter_swap(first++, --last))
        friend void iter_swap(iterator& lhs, iterator& rhs) noexcept
        {
            ++calls;
            if constexpr (std::is_same_v<T, tracked>)
            {
                std::swap(lhs.p->value, rhs.p->value);
            }
            else
            {
                std::swap(*lhs.p, *rhs.p);
            }
        }

        T* p = nullptr;
    };

    static_assert(
        std::contiguous_iterator<iterator<int, std::contiguous_iterator_tag>>);
    static_assert(
        std::forward_iterator<iterator<int, std::forward_iterator_tag>> &&
        !std::bidirectional_iterator<iterator<int, std::forward_iterator_tag>>);

    // Runs f(first, last, other, dest) on count elements, other are count more
    // elements and dest is a pointer to count other ones, and expected(first,
    // last, other, dest) with pointers, which has to give the same elements:
    // both return the size of their result, at the front of the range or
    // (AtEnd) at its end.
    template <typename T, typename Tag, bool AtEnd, typename F,
        typename Expected>
    void test(F const& f, Expected const& expected, std::size_t const count)
    {
        auto const make = [count](int const factor) {
            std::vector<T> result;
            result.reserve(count);
            for (std::size_t i = 0; i != count; ++i)
            {
                // (pairs of equal elements, for unique)
                result.emplace_back(static_cast<int>(i / 2 * factor % 1009));
            }
            return result;
        };
        std::vector<T> a = make(7919), b = make(31), d(count);
        std::vector<T> a1 = a, b1 = b, d1 = d;

        if constexpr (std::is_same_v<T, tracked>)
        {
            tracked::range_begin = a.data();
            tracked::range_end = a.data() + count;
        }
        calls = 0;
        bypassed = 0;

        using iterator_type = iterator<T, Tag>;
        std::size_t const size = f(iterator_type{a.data()},
            iterator_type{a.data() + count}, iterator_type{b.data()}, d.data());

        HPX_TEST_NEQ(calls.load(), std::size_t(0));
        HPX_TEST_EQ(bypassed.load(), std::size_t(0));

        tracked::range_begin = nullptr;
        tracked::range_end = nullptr;

        std::size_t const expected_size =
            expected(a1.data(), a1.data() + count, b1.data(), d1.data());
        HPX_TEST_EQ(size, expected_size);

        // (the other elements are unspecified)
        auto const begin =
            static_cast<std::ptrdiff_t>(AtEnd ? count - expected_size : 0);
        auto const end = begin + static_cast<std::ptrdiff_t>(expected_size);
        HPX_TEST(
            std::equal(a.begin() + begin, a.begin() + end, a1.begin() + begin));
        HPX_TEST(b == b1);
        HPX_TEST(d == d1);
    }

    template <typename Tag, bool AtEnd = false, typename F, typename Expected>
    void test_elements(
        F const& f, Expected const& expected, std::size_t const count = 40000)
    {
        test<tracked, Tag, AtEnd>(f, expected, count);
        test<int, Tag, AtEnd>(f, expected, count);
    }

    template <typename Tag, typename ExPolicy>
    void test_forward(ExPolicy const& policy)
    {
        constexpr std::size_t count = 40000;
        auto const pred = [](auto const& v) { return value_of(v) % 3 == 0; };
        auto const size = [](auto first, auto last) {
            return static_cast<std::size_t>(std::distance(first, last));
        };

        test_elements<Tag>(
            [&](auto first, auto last, auto other, auto*) {
                hpx::swap_ranges(policy, first, last, other);
                return count;
            },
            [&](auto* first, auto* last, auto* other, auto*) {
                std::swap_ranges(first, last, other);
                return count;
            });
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                hpx::rotate(policy, first, std::next(first, count / 3), last);
                return count;
            },
            [&](auto* first, auto* last, auto*, auto*) {
                std::rotate(first, first + count / 3, last);
                return count;
            });
        // (the order of the elements is not specified)
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                auto const sorted_values = [&] {
                    std::vector<int> values(size(first, last));
                    std::transform(first, last, values.begin(),
                        [](auto const& v) { return value_of(v); });
                    std::sort(values.begin(), values.end());
                    return values;
                };
                auto const values = sorted_values();
                auto const middle = hpx::partition(policy, first, last, pred);
                HPX_TEST(std::all_of(first, middle, pred));
                HPX_TEST(std::none_of(middle, last, pred));
                HPX_TEST(sorted_values() == values);
                return std::size_t(0);
            },
            [](auto*, auto*, auto*, auto*) { return std::size_t(0); });
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                return size(first, hpx::shift_left(policy, first, last, 7));
            },
            [&](auto* first, auto* last, auto*, auto*) {
                return size(first, std::shift_left(first, last, 7));
            });
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                return size(first, hpx::remove_if(policy, first, last, pred));
            },
            [&](auto* first, auto* last, auto*, auto*) {
                return size(first, std::remove_if(first, last, pred));
            });
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                using value_type = std::iter_value_t<decltype(first)>;
                return size(
                    first, hpx::remove(policy, first, last, value_type(5)));
            },
            [&](auto* first, auto* last, auto*, auto*) {
                using value_type = std::iter_value_t<decltype(first)>;
                return size(first, std::remove(first, last, value_type(5)));
            });
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                return size(first, hpx::unique(policy, first, last));
            },
            [&](auto* first, auto* last, auto*, auto*) {
                return size(first, std::unique(first, last));
            });
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto* dest) {
                hpx::move(policy, first, last, dest);
                return std::size_t(0);
            },
            [&](auto* first, auto* last, auto*, auto* dest) {
                std::move(first, last, dest);
                return std::size_t(0);
            });
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto* dest) {
                hpx::uninitialized_move(policy, first, last, dest);
                return std::size_t(0);
            },
            [&](auto* first, auto* last, auto*, auto* dest) {
                std::move(first, last, dest);
                return std::size_t(0);
            });
    }

    template <typename Tag, typename ExPolicy>
    void test_bidirectional(ExPolicy const& policy)
    {
        constexpr std::size_t count = 40000;
        auto const pred = [](auto const& v) { return value_of(v) % 3 == 0; };

        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                hpx::reverse(policy, first, last);
                return count;
            },
            [&](auto* first, auto* last, auto*, auto*) {
                std::reverse(first, last);
                return count;
            });
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                // the function call operator doesn't have to be const
                hpx::stable_partition(policy, first, last,
                    [pred](auto const& value) mutable { return pred(value); });
                return count;
            },
            [&](auto* first, auto* last, auto*, auto*) {
                std::stable_partition(first, last, pred);
                return count;
            });

        test_elements<Tag, true>(
            [&](auto first, auto last, auto, auto*) {
                auto const it = hpx::shift_right(policy, first, last, 7);
                return static_cast<std::size_t>(std::distance(it, last));
            },
            [&](auto* first, auto* last, auto*, auto*) {
                return static_cast<std::size_t>(
                    last - std::shift_right(first, last, 7));
            });
    }

    // The parts of remove_if and unique keep some of their elements, which move
    // together in parallel for enough elements.
    template <typename Tag, typename ExPolicy>
    void test_large(ExPolicy const& policy)
    {
        constexpr std::size_t count = 2000000;
        hpx::execution::experimental::num_cores const cores(4);
        auto const pred = [](auto const& v) { return value_of(v) % 3 == 0; };

        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                return static_cast<std::size_t>(
                    hpx::remove_if(policy.with(cores), first, last, pred) -
                    first);
            },
            [&](auto* first, auto* last, auto*, auto*) {
                return static_cast<std::size_t>(
                    std::remove_if(first, last, pred) - first);
            },
            count);
        test_elements<Tag>(
            [&](auto first, auto last, auto, auto*) {
                return static_cast<std::size_t>(
                    hpx::unique(policy.with(cores), first, last) - first);
            },
            [&](auto* first, auto* last, auto*, auto*) {
                return static_cast<std::size_t>(
                    std::unique(first, last) - first);
            },
            count);
    }

    template <typename ExPolicy>
    void test_customizations(ExPolicy const& policy)
    {
        test_forward<std::forward_iterator_tag>(policy);
        test_forward<std::bidirectional_iterator_tag>(policy);
        test_forward<std::random_access_iterator_tag>(policy);
        test_forward<std::contiguous_iterator_tag>(policy);

        test_bidirectional<std::bidirectional_iterator_tag>(policy);
        test_bidirectional<std::random_access_iterator_tag>(policy);
        test_bidirectional<std::contiguous_iterator_tag>(policy);

        test_large<std::random_access_iterator_tag>(policy);
        test_large<std::contiguous_iterator_tag>(policy);
    }
}    // namespace customizations
