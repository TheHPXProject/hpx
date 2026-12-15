//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/detail/pdq_block_sort.hpp
/// Sequential pattern-defeating branchless BlockQuicksort (Edelkamp & Weiss,
/// ACM JEA 2019; Peters, arXiv:2106.05123) with a heapsort worst-case guard;
/// short ranges of builtin keys go through sort_short_range_t, which other
/// implementations may customize.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <bit>
#include <functional>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Standard comparator and identity projection recognition.
    enum class sort_order_kind
    {
        none,
        ascending,
        descending
    };

    template <typename Comp, typename T>
    struct sort_standard_order
      : std::integral_constant<sort_order_kind, sort_order_kind::none>
    {
    };

    template <typename T>
    struct sort_standard_order<std::less<T>, T>
      : std::integral_constant<sort_order_kind, sort_order_kind::ascending>
    {
    };
    template <typename T>
    struct sort_standard_order<std::less<>, T>
      : std::integral_constant<sort_order_kind, sort_order_kind::ascending>
    {
    };
    template <typename T>
    struct sort_standard_order<std::ranges::less, T>
      : std::integral_constant<sort_order_kind, sort_order_kind::ascending>
    {
    };
    template <typename T>
    struct sort_standard_order<hpx::parallel::detail::less, T>
      : std::integral_constant<sort_order_kind, sort_order_kind::ascending>
    {
    };

    template <typename T>
    struct sort_standard_order<std::greater<T>, T>
      : std::integral_constant<sort_order_kind, sort_order_kind::descending>
    {
    };
    template <typename T>
    struct sort_standard_order<std::greater<>, T>
      : std::integral_constant<sort_order_kind, sort_order_kind::descending>
    {
    };
    template <typename T>
    struct sort_standard_order<std::ranges::greater, T>
      : std::integral_constant<sort_order_kind, sort_order_kind::descending>
    {
    };
    template <typename T>
    struct sort_standard_order<hpx::parallel::detail::greater, T>
      : std::integral_constant<sort_order_kind, sort_order_kind::descending>
    {
    };

    template <typename Comp, typename T>
    inline constexpr sort_order_kind sort_standard_order_v =
        sort_standard_order<std::decay_t<Comp>, std::decay_t<T>>::value;

    template <typename Proj>
    inline constexpr bool sort_is_identity_v =
        std::is_same_v<std::decay_t<Proj>, hpx::identity> ||
        std::is_same_v<std::decay_t<Proj>, std::identity>;

    ///////////////////////////////////////////////////////////////////////////
    // The sort of a short contiguous range [first, first + n) of builtin
    // keys in the order of comp, std::less or std::greater (see
    // sort_standard_order_v), as one step of a sort under the execution
    // policy ExPolicy: sorts the range and returns true, or returns false
    // and leaves the range to the caller. By default it takes no range;
    // other implementations (vectorized sorting networks, for instance)
    // customize it with hpx_invoke. A customization's result can't differ
    // from that of another sort:
    // keys that are equal under these comparisons are indistinguishable,
    // except for -0.0 and +0.0, which an unstable sort may put in any order.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sort_short_range_t final
      : hpx::detail::tag_dispatch<sort_short_range_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename T, typename Comp>
        static constexpr bool invoke_default(
            T*, std::size_t, Comp const&) noexcept
        {
            return false;
        }
    };

    // The largest number of elements of T in the order of Comp that
    // sort_short_range_t<ExPolicy> sorts quickly, called with
    // std::type_identity<T> and std::type_identity<Comp> (in constant
    // expressions); 0, the default, if it takes no range of these.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sort_short_range_size_t final
      : hpx::detail::tag_dispatch<sort_short_range_size_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename T, typename Comp>
        static constexpr std::size_t invoke_default(
            std::type_identity<T>, std::type_identity<Comp>) noexcept
        {
            return 0;
        }
    };

    // The number of elements of T in the order of Comp that
    // sort_short_range_t<ExPolicy> handles in a step of the size of a
    // comparison, called like sort_short_range_size_t: one, the default,
    // unless it sorts them with packs (see merge_elements_per_step_t).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sort_short_range_elements_per_step_t final
      : hpx::detail::tag_dispatch<
            sort_short_range_elements_per_step_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename T, typename Comp>
        static constexpr std::size_t invoke_default(
            std::type_identity<T>, std::type_identity<Comp>) noexcept
        {
            return 1;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Branchless BlockQuicksort + pattern-defeating Quicksort (pdqsort).
    namespace pdq_detail {

        template <typename RandomIt, typename Comp>
        HPX_FORCEINLINE void sort2(RandomIt a, RandomIt b, Comp& comp)
        {
            if (HPX_INVOKE(comp, *b, *a))
                std::iter_swap(a, b);
        }

        template <typename RandomIt, typename Comp>
        HPX_FORCEINLINE void sort3(
            RandomIt a, RandomIt b, RandomIt c, Comp& comp)
        {
            sort2(a, b, comp);
            sort2(b, c, comp);
            sort2(a, b, comp);
        }

        template <typename RandomIt, typename Comp>
        HPX_FORCEINLINE void sort4(RandomIt a, Comp& comp)
        {
            sort2(a + 0, a + 1, comp);
            sort2(a + 2, a + 3, comp);
            sort2(a + 0, a + 2, comp);
            sort2(a + 1, a + 3, comp);
            sort2(a + 1, a + 2, comp);
        }

        template <bool Guarded, typename RandomIt, typename Comp>
        inline void insertion_sort_core(
            RandomIt first, RandomIt last, Comp& comp)
        {
            if (first == last)
                return;
            for (RandomIt cur = first + 1; cur != last; ++cur)
            {
                RandomIt sift = cur, sift_1 = cur - 1;
                if (HPX_INVOKE(comp, *sift, *sift_1))
                {
                    auto tmp = HPX_MOVE(*sift);
                    do
                    {
                        *sift-- = HPX_MOVE(*sift_1);
                    } while ((!Guarded || sift != first) &&
                        HPX_INVOKE(comp, tmp, *--sift_1));
                    *sift = HPX_MOVE(tmp);
                }
            }
        }

        template <typename RandomIt, typename Comp>
        inline bool partial_insertion_sort_it(
            RandomIt first, RandomIt last, Comp& comp)
        {
            if (first == last)
                return true;
            std::size_t moves = 0;
            for (RandomIt cur = first + 1; cur != last; ++cur)
            {
                RandomIt sift = cur, sift_1 = cur - 1;
                if (HPX_INVOKE(comp, *sift, *sift_1))
                {
                    auto tmp = HPX_MOVE(*sift);
                    do
                    {
                        *sift-- = HPX_MOVE(*sift_1);
                    } while (sift != first && HPX_INVOKE(comp, tmp, *--sift_1));
                    *sift = HPX_MOVE(tmp);
                    moves += static_cast<std::size_t>(cur - sift);
                    if (moves > 8)
                        return false;
                }
            }
            return true;
        }

        template <typename ExPolicy, typename RandomIt, typename Comp>
        inline void sort_small_leaf(
            RandomIt first, RandomIt last, Comp& comp, bool leftmost)
        {
            std::size_t const n = static_cast<std::size_t>(last - first);
            if (n <= 1)
                return;
            if (n == 2)
            {
                sort2(first, first + 1, comp);
                return;
            }
            if (n == 3)
            {
                sort3(first, first + 1, first + 2, comp);
                return;
            }
            if (n == 4)
            {
                sort4(first, comp);
                return;
            }

            using T = std::iter_value_t<RandomIt>;
            if constexpr (std::contiguous_iterator<RandomIt> &&
                !std::is_volatile_v<
                    std::remove_reference_t<std::iter_reference_t<RandomIt>>> &&
                sort_standard_order_v<Comp, T> != sort_order_kind::none)
            {
                if (sort_short_range_t<ExPolicy>{}(
                        std::to_address(first), n, comp))
                {
                    return;
                }
            }
            if (leftmost)
                insertion_sort_core<true>(first, last, comp);
            else
                insertion_sort_core<false>(first, last, comp);
        }

        template <typename RandomIt>
        inline void swap_offsets(RandomIt first, RandomIt last,
            std::uint8_t const* offsets_l, std::uint8_t const* offsets_r,
            std::size_t num)
        {
            using T = std::iter_value_t<RandomIt>;
            if constexpr (sizeof(T) <= 8 && std::is_trivially_copyable_v<T>)
            {
                for (std::size_t i = 0; i < num; ++i)
                    std::iter_swap(first + offsets_l[i], last - offsets_r[i]);
            }
            else if (num > 0)
            {
                RandomIt l = first + offsets_l[0], r = last - offsets_r[0];
                auto tmp = HPX_MOVE(*l);
                *l = HPX_MOVE(*r);
                for (std::size_t i = 1; i < num; ++i)
                {
                    l = first + offsets_l[i];
                    *r = HPX_MOVE(*l);
                    r = last - offsets_r[i];
                    *l = HPX_MOVE(*r);
                }
                *r = HPX_MOVE(tmp);
            }
        }

        template <typename RandomIt, typename Comp>
        inline std::pair<RandomIt, bool> partition_right_branchless(
            RandomIt first, RandomIt last, Comp& comp)
        {
            using T = std::iter_value_t<RandomIt>;
            constexpr std::size_t block_size = 64;

            T pivot(HPX_MOVE(*first));
            RandomIt f = first, l = last;
            while (HPX_INVOKE(comp, *++f, pivot))
            {
            }
            if (f - 1 == first)
            {
                while (f < l)
                {
                    --l;
                    if (HPX_INVOKE(comp, *l, pivot))
                        break;
                }
            }
            else
                while (!HPX_INVOKE(comp, *--l, pivot))
                {
                }

            bool const already_partitioned = (f >= l);
            if (!already_partitioned)
            {
                std::iter_swap(f, l);
                ++f;

                alignas(64) std::uint8_t offsets_l[2 * block_size];
                alignas(64) std::uint8_t offsets_r[2 * block_size];
                RandomIt offsets_l_base = f, offsets_r_base = l;
                std::size_t num_l = 0, num_r = 0, start_l = 0, start_r = 0;

                while (static_cast<std::size_t>(l - f) >= 2 * block_size)
                {
                    if (num_l == 0)
                    {
                        start_l = 0;
                        offsets_l_base = f;
                        for (std::uint8_t i = 0; i < block_size;)
                        {
                            offsets_l[num_l] = i++;
                            num_l += !HPX_INVOKE(comp, *f, pivot);
                            ++f;
                            offsets_l[num_l] = i++;
                            num_l += !HPX_INVOKE(comp, *f, pivot);
                            ++f;
                            offsets_l[num_l] = i++;
                            num_l += !HPX_INVOKE(comp, *f, pivot);
                            ++f;
                            offsets_l[num_l] = i++;
                            num_l += !HPX_INVOKE(comp, *f, pivot);
                            ++f;
                            offsets_l[num_l] = i++;
                            num_l += !HPX_INVOKE(comp, *f, pivot);
                            ++f;
                            offsets_l[num_l] = i++;
                            num_l += !HPX_INVOKE(comp, *f, pivot);
                            ++f;
                            offsets_l[num_l] = i++;
                            num_l += !HPX_INVOKE(comp, *f, pivot);
                            ++f;
                            offsets_l[num_l] = i++;
                            num_l += !HPX_INVOKE(comp, *f, pivot);
                            ++f;
                        }
                    }
                    if (num_r == 0)
                    {
                        start_r = 0;
                        offsets_r_base = l;
                        for (std::uint8_t i = 1; i <= block_size;)
                        {
                            --l;
                            offsets_r[num_r] = i++;
                            num_r += HPX_INVOKE(comp, *l, pivot);
                            --l;
                            offsets_r[num_r] = i++;
                            num_r += HPX_INVOKE(comp, *l, pivot);
                            --l;
                            offsets_r[num_r] = i++;
                            num_r += HPX_INVOKE(comp, *l, pivot);
                            --l;
                            offsets_r[num_r] = i++;
                            num_r += HPX_INVOKE(comp, *l, pivot);
                            --l;
                            offsets_r[num_r] = i++;
                            num_r += HPX_INVOKE(comp, *l, pivot);
                            --l;
                            offsets_r[num_r] = i++;
                            num_r += HPX_INVOKE(comp, *l, pivot);
                            --l;
                            offsets_r[num_r] = i++;
                            num_r += HPX_INVOKE(comp, *l, pivot);
                            --l;
                            offsets_r[num_r] = i++;
                            num_r += HPX_INVOKE(comp, *l, pivot);
                        }
                    }
                    std::size_t const num = (std::min) (num_l, num_r);
                    swap_offsets(offsets_l_base, offsets_r_base,
                        offsets_l + start_l, offsets_r + start_r, num);
                    num_l -= num;
                    num_r -= num;
                    start_l += num;
                    start_r += num;
                }

                std::size_t const rem = static_cast<std::size_t>(l - f);
                std::size_t const l_size =
                    (num_l == 0) ? ((num_r == 0) ? rem / 2 : rem) : 0;
                std::size_t const r_size = rem - l_size;

                if (l_size > 0)
                {
                    start_l = 0;
                    offsets_l_base = f;
                    for (std::size_t i = 0; i < l_size; ++i, ++f)
                    {
                        offsets_l[num_l] = static_cast<std::uint8_t>(i);
                        num_l += !HPX_INVOKE(comp, *f, pivot);
                    }
                }
                if (r_size > 0)
                {
                    start_r = 0;
                    offsets_r_base = l;
                    for (std::size_t i = 1; i <= r_size; ++i)
                    {
                        --l;
                        offsets_r[num_r] = static_cast<std::uint8_t>(i);
                        num_r += HPX_INVOKE(comp, *l, pivot);
                    }
                }

                std::size_t const num = (std::min) (num_l, num_r);
                swap_offsets(offsets_l_base, offsets_r_base,
                    offsets_l + start_l, offsets_r + start_r, num);
                num_l -= num;
                num_r -= num;
                start_l += num;
                start_r += num;

                if (num_l > 0)
                {
                    while (num_l > 0)
                    {
                        --num_l;
                        std::iter_swap(
                            --f, offsets_l_base + offsets_l[start_l + num_l]);
                    }
                }
                else if (num_r > 0)
                {
                    while (num_r > 0)
                    {
                        --num_r;
                        std::iter_swap(
                            l, offsets_r_base - offsets_r[start_r + num_r]);
                        ++l;
                    }
                    f = l;
                }
            }

            RandomIt const pivot_pos = f - 1;
            if (pivot_pos != first)
                *first = HPX_MOVE(*pivot_pos);
            *pivot_pos = HPX_MOVE(pivot);
            return {pivot_pos, already_partitioned};
        }

        // Partition elements equal to pivot to the left to skip duplicates in O(1).
        template <typename RandomIt, typename Comp>
        inline RandomIt partition_left(
            RandomIt first, RandomIt last, Comp& comp)
        {
            using T = std::iter_value_t<RandomIt>;
            T pivot(HPX_MOVE(*first));
            RandomIt f = first, l = last;
            for (;;)
            {
                if (--l == first)
                {
                    *first = HPX_MOVE(pivot);
                    return first;
                }
                if (!HPX_INVOKE(comp, pivot, *l))
                    break;
            }
            for (;;)
            {
                ++f;
                while (f < l && !HPX_INVOKE(comp, pivot, *f))
                {
                    ++f;
                }
                if (f >= l)
                    break;
                std::iter_swap(f, l);
                while (HPX_INVOKE(comp, pivot, *--l))
                {
                }
                if (f >= l)
                    break;
            }
            *first = HPX_MOVE(*l);
            *l = HPX_MOVE(pivot);
            return l;
        }

        template <typename ExPolicy, typename RandomIt, typename Comp>
        inline void pdq_block_loop(RandomIt first, RandomIt last, Comp& comp,
            int bad_allowed, bool leftmost)
        {
            // leaves of up to 24 elements, or as many as sort_short_range_t
            // sorts quickly (up to 64)
            constexpr std::size_t leaf_thresh = []() constexpr -> std::size_t {
                using T = std::iter_value_t<RandomIt>;
                if constexpr (std::contiguous_iterator<RandomIt> &&
                    !std::is_volatile_v<std::remove_reference_t<
                        std::iter_reference_t<RandomIt>>> &&
                    sort_standard_order_v<Comp, T> != sort_order_kind::none)
                {
                    constexpr std::size_t m =
                        sort_short_range_size_t<ExPolicy>{}(
                            std::type_identity<T>{},
                            std::type_identity<std::decay_t<Comp>>{});
                    return (m >= 16 && m <= 64) ? m : 24;
                }
                else
                {
                    return 24;
                }
            }();

            auto break_patterns = [](RandomIt lo, RandomIt hi,
                                      std::size_t len) {
                auto const q = static_cast<std::ptrdiff_t>(len / 4);
                std::iter_swap(lo, lo + q);
                std::iter_swap(hi - 1, hi - q);
                if (len > 128)
                {
                    std::iter_swap(lo + 1, lo + (q + 1));
                    std::iter_swap(lo + 2, lo + (q + 2));
                    std::iter_swap(hi - 2, hi - (q + 1));
                    std::iter_swap(hi - 3, hi - (q + 2));
                }
            };

            for (;;)
            {
                std::size_t const size = static_cast<std::size_t>(last - first);
                if (size <= leaf_thresh)
                {
                    sort_small_leaf<ExPolicy>(first, last, comp, leftmost);
                    return;
                }

                auto const s2 = static_cast<std::ptrdiff_t>(size / 2);
                if (size > 128)
                {
                    sort3(first, first + s2, last - 1, comp);
                    sort3(first + 1, first + (s2 - 1), last - 2, comp);
                    sort3(first + 2, first + (s2 + 1), last - 3, comp);
                    sort3(first + (s2 - 1), first + s2, first + (s2 + 1), comp);
                    std::iter_swap(first, first + s2);
                }
                else
                {
                    sort3(first + s2, first, last - 1, comp);
                }

                if (!leftmost && !HPX_INVOKE(comp, *(first - 1), *first))
                {
                    first = partition_left(first, last, comp) + 1;
                    continue;
                }

                auto const [pivot_pos, already_partitioned] =
                    partition_right_branchless(first, last, comp);
                std::size_t const l_size =
                    static_cast<std::size_t>(pivot_pos - first);
                std::size_t const r_size =
                    static_cast<std::size_t>(last - (pivot_pos + 1));

                if ((l_size < size / 8) || (r_size < size / 8))
                {
                    if (--bad_allowed == 0)
                    {
                        auto heap_comp = [&comp](auto const& a, auto const& b) {
                            return static_cast<bool>(HPX_INVOKE(comp, a, b));
                        };
                        std::make_heap(first, last, heap_comp);
                        std::sort_heap(first, last, heap_comp);
                        return;
                    }
                    if (l_size >= leaf_thresh)
                        break_patterns(first, pivot_pos, l_size);
                    if (r_size >= leaf_thresh)
                        break_patterns(pivot_pos + 1, last, r_size);
                }
                else if (already_partitioned)
                {
                    if (partial_insertion_sort_it(first, pivot_pos, comp) &&
                        partial_insertion_sort_it(pivot_pos + 1, last, comp))
                        return;
                }

                if (l_size < r_size)
                {
                    pdq_block_loop<ExPolicy>(
                        first, pivot_pos, comp, bad_allowed, leftmost);
                    first = pivot_pos + 1;
                    leftmost = false;
                }
                else
                {
                    pdq_block_loop<ExPolicy>(
                        pivot_pos + 1, last, comp, bad_allowed, false);
                    last = pivot_pos;
                }
            }
        }
    }    // namespace pdq_detail

    // Sort [first, last) on the calling thread as one step of a sort under
    // the execution policy ExPolicy, whose customizations of
    // sort_short_range_t sort the short ranges.
    template <typename ExPolicy, typename RandomIt, typename Comp>
    inline void pdq_block_sort(RandomIt first, RandomIt last, Comp& comp)
    {
        std::size_t const n = static_cast<std::size_t>(last - first);
        if (n <= 1)
            return;

        if (n >= 32)
        {
            bool looks_rev = true;
            for (std::size_t i = 0; i < 12; ++i)
            {
                auto const idx =
                    static_cast<std::ptrdiff_t>((i * (n - 1)) / 12);
                auto const nxt =
                    static_cast<std::ptrdiff_t>(((i + 1) * (n - 1)) / 12);
                if (!HPX_INVOKE(comp, first[nxt], first[idx]))
                {
                    looks_rev = false;
                    break;
                }
            }
            if (looks_rev)
            {
                bool all_non_inc = true;
                for (std::size_t i = 1; i < n; ++i)
                {
                    auto const pi = static_cast<std::ptrdiff_t>(i);
                    if (HPX_INVOKE(comp, first[pi - 1], first[pi]))
                    {
                        all_non_inc = false;
                        break;
                    }
                }
                if (all_non_inc)
                {
                    std::reverse(first, last);
                    return;
                }
            }
        }

        pdq_detail::pdq_block_loop<ExPolicy>(
            first, last, comp, static_cast<int>(std::bit_width(n)), true);
    }
}    // namespace hpx::parallel::detail
