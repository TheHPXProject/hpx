//  Copyright (c) 2020 Hartmut Kaiser
//  Copyright (c) 2021 Giannis Gonidelis
//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/compare_projected.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // provide implementation of std::find supporting iterators/sentinels
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_find_t final
      : hpx::detail::tag_dispatch<sequential_find_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iterator, typename Sentinel, typename T,
            typename Proj = hpx::identity>
        static constexpr Iterator invoke_default(
            Iterator first, Sentinel last, T const& value, Proj proj = Proj())
        {
            return util::loop_pred<std::decay_t<ExPolicy>>(first, last,
                [&value, &proj](auto const& curr) HPX_LAMBDA_FORCEINLINE {
                    return HPX_INVOKE(proj, *curr) == value;
                });
        }

        template <typename FwdIter, typename Token, typename T, typename Proj>
        static constexpr void invoke_default(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok,
            T const& val, Proj&& proj)
        {
            util::const_loop_idx_n<ExPolicy>(base_idx, part_begin, part_count,
                tok,
                [&val, &proj, &tok](auto&& v, std::size_t i)
                    HPX_LAMBDA_FORCEINLINE -> void {
                        if (HPX_INVOKE(proj, v) == val)
                        {
                            tok.cancel(i);
                        }
                    });
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_find_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::find;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_find_t<policy_kind_t<ExPolicy>>
        sequential_find = sequential_find_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename T, typename Proj = hpx::identity>
    constexpr Iterator sequential_find(
        Iterator first, Sentinel last, T const& val, Proj proj = Proj())
    {
        return sequential_find_t<policy_kind_t<ExPolicy>>{}(
            first, last, val, proj);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename T, typename Proj>
    constexpr void sequential_find(std::size_t base_idx, FwdIter part_begin,
        std::size_t part_count, Token& tok, T const& val, Proj&& proj)
    {
        return sequential_find_t<policy_kind_t<ExPolicy>>{}(base_idx,
            part_begin, part_count, tok, val, HPX_FORWARD(Proj, proj));
    }
#endif

    // provide implementation of std::find_if supporting iterators/sentinels
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_find_if_t final
      : hpx::detail::tag_dispatch<sequential_find_if_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iterator, typename Sentinel, typename Pred,
            typename Proj = hpx::identity>
        static inline constexpr Iterator invoke_default(
            Iterator first, Sentinel last, Pred pred, Proj proj = Proj())
        {
            return util::loop_pred<ExPolicy>(first, last,
                [&pred, &proj](auto const& curr) HPX_LAMBDA_FORCEINLINE {
                    return HPX_INVOKE(pred, HPX_INVOKE(proj, *curr));
                });
        }

        template <typename FwdIter, typename Token, typename F, typename Proj>
        static inline constexpr void invoke_default(FwdIter part_begin,
            std::size_t part_count, Token& tok, F&& op, Proj&& proj)
        {
            util::const_loop_n<std::decay_t<ExPolicy>>(part_begin, part_count,
                tok,
                [&op, &tok, &proj](auto const& curr) HPX_LAMBDA_FORCEINLINE {
                    if (HPX_INVOKE(op, HPX_INVOKE(proj, *curr)))
                    {
                        tok.cancel();
                    }
                });
        }

        template <typename FwdIter, typename Token, typename F, typename Proj>
        static inline constexpr void invoke_default(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok, F&& f,
            Proj&& proj)
        {
            util::const_loop_idx_n<ExPolicy>(base_idx, part_begin, part_count,
                tok,
                [&f, &proj, &tok](auto&& v, std::size_t i)
                    HPX_LAMBDA_FORCEINLINE -> void {
                        if (HPX_INVOKE(f, HPX_INVOKE(proj, v)))
                        {
                            tok.cancel(i);
                        }
                    });
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_find_if_t<ExPolicy> sequential_find_if =
        sequential_find_if_t<ExPolicy>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename Pred, typename Proj = hpx::identity>
    inline constexpr Iterator sequential_find_if(
        Iterator first, Sentinel last, Pred pred, Proj proj = Proj())
    {
        return sequential_find_if_t<ExPolicy>{}(first, last, pred, proj);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename F, typename Proj>
    inline constexpr void sequential_find_if(FwdIter part_begin,
        std::size_t part_count, Token& tok, F&& op, Proj&& proj)
    {
        return sequential_find_if_t<ExPolicy>{}(part_begin, part_count, tok,
            HPX_FORWARD(F, op), HPX_FORWARD(Proj, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename F, typename Proj>
    inline constexpr void sequential_find_if(std::size_t base_idx,
        FwdIter part_begin, std::size_t part_count, Token& tok, F&& f,
        Proj&& proj)
    {
        return sequential_find_if_t<ExPolicy>{}(base_idx, part_begin,
            part_count, tok, HPX_FORWARD(F, f), HPX_FORWARD(Proj, proj));
    }
#endif

    // provide implementation of std::find_if_not supporting iterators/sentinels
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_find_if_not_t final
      : hpx::detail::tag_dispatch<sequential_find_if_not_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iterator, typename Sentinel, typename Pred,
            typename Proj = hpx::identity>
        static inline constexpr Iterator invoke_default(
            Iterator first, Sentinel last, Pred pred, Proj proj = Proj())
        {
            return util::loop_pred<ExPolicy>(first, last,
                [&pred, &proj](auto const& curr) HPX_LAMBDA_FORCEINLINE {
                    return !HPX_INVOKE(pred, HPX_INVOKE(proj, *curr));
                });
        }

        template <typename FwdIter, typename Token, typename F, typename Proj>
        static inline constexpr void invoke_default(FwdIter part_begin,
            std::size_t part_count, Token& tok, F&& op, Proj&& proj)
        {
            util::const_loop_n<std::decay_t<ExPolicy>>(part_begin, part_count,
                tok,
                [&op, &tok, &proj](auto const& curr) HPX_LAMBDA_FORCEINLINE {
                    if (!HPX_INVOKE(op, HPX_INVOKE(proj, *curr)))
                    {
                        tok.cancel();
                    }
                });
        }

        template <typename FwdIter, typename Token, typename F, typename Proj>
        static inline constexpr void invoke_default(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok, F&& f,
            Proj&& proj)
        {
            util::const_loop_idx_n<ExPolicy>(base_idx, part_begin, part_count,
                tok,
                [&f, &proj, &tok](auto&& v, std::size_t i)
                    HPX_LAMBDA_FORCEINLINE -> void {
                        if (!HPX_INVOKE(f, HPX_INVOKE(proj, v)))
                        {
                            tok.cancel(i);
                        }
                    });
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_find_if_not_t<ExPolicy> sequential_find_if_not =
        sequential_find_if_not_t<ExPolicy>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename Pred, typename Proj = hpx::identity>
    inline constexpr Iterator sequential_find_if_not(
        Iterator first, Sentinel last, Pred pred, Proj proj = Proj())
    {
        return sequential_find_if_not_t<ExPolicy>{}(first, last, pred, proj);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename F, typename Proj>
    inline constexpr void sequential_find_if_not(FwdIter part_begin,
        std::size_t part_count, Token& tok, F&& op, Proj&& proj)
    {
        return sequential_find_if_not_t<ExPolicy>{}(part_begin, part_count, tok,
            HPX_FORWARD(F, op), HPX_FORWARD(Proj, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename F, typename Proj>
    inline constexpr void sequential_find_if_not(std::size_t base_idx,
        FwdIter part_begin, std::size_t part_count, Token& tok, F&& f,
        Proj&& proj)
    {
        return sequential_find_if_not_t<ExPolicy>{}(base_idx, part_begin,
            part_count, tok, HPX_FORWARD(F, f), HPX_FORWARD(Proj, proj));
    }
#endif

    // provide implementation of std::find_end supporting iterators/sentinels
    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Sent1,
        typename Iter2, typename Sent2, typename Pred, typename Proj1,
        typename Proj2>
    constexpr Iter1 sequential_search(Iter1 first1, Sent1 last1, Iter2 first2,
        Sent2 last2, Pred&& op, Proj1&& proj1, Proj2&& proj2)
    {
        for (/**/; /**/; ++first1)
        {
            Iter1 it1 = first1;
            for (Iter2 it2 = first2; /**/; (void) ++it1, ++it2)
            {
                if (it2 == last2)
                {
                    return first1;
                }
                if (it1 == last1)
                {
                    // it1 is at the end of the range (last1 may be a
                    // sentinel of a different type)
                    return it1;
                }
                if (!HPX_INVOKE(
                        op, HPX_INVOKE(proj1, *it1), HPX_INVOKE(proj2, *it2)))
                {
                    break;
                }
            }
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_find_end_t final
      : hpx::detail::tag_dispatch<sequential_find_end_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iter1, typename Sent1, typename Iter2,
            typename Sent2, typename Pred, typename Proj1, typename Proj2>
        static inline constexpr Iter1 invoke_default(Iter1 first1, Sent1 last1,
            Iter2 first2, Sent2 last2, Pred&& op, Proj1&& proj1, Proj2&& proj2)
        {
            if (first2 == last2)
            {
                return detail::advance_to_sentinel(first1, last1);
            }

            // without a match this is already an iterator to the end of the
            // range (last1 may be a sentinel of a different type)
            Iter1 result = sequential_search(
                first1, last1, first2, last2, op, proj1, proj2);

            while (result != last1)
            {
                first1 = result;
                ++first1;

                Iter1 new_result = sequential_search(
                    first1, last1, first2, last2, op, proj1, proj2);

                if (new_result == last1)
                {
                    break;
                }
                result = new_result;
            }
            return result;
        }

        template <typename Iter1, typename Iter2, typename Token, typename Pred,
            typename Proj1, typename Proj2>
        static inline constexpr void invoke_default(Iter1 it, Iter2 first2,
            std::size_t base_idx, std::size_t part_size, std::size_t diff,
            Token& tok, Pred&& op, Proj1&& proj1, Proj2&& proj2)
        {
            using reference = typename std::iterator_traits<Iter1>::reference;

            // loop_idx_n passes the element, not an iterator to it, so keep
            // an iterator in step with it to walk the rest of the candidate
            // match
            Iter1 curr = it;
            util::const_loop_idx_n<ExPolicy>(base_idx, it, part_size, tok,
                [=, &tok, &curr, &op, &proj1, &proj2](
                    reference t, std::size_t i) HPX_LAMBDA_FORCEINLINE -> void {
                    ++curr;

                    // Note: replacing the invoke() with HPX_INVOKE()
                    // below makes gcc generate errors
                    if (hpx::invoke(op, hpx::invoke(proj1, t),
                            hpx::invoke(proj2, *first2)))
                    {
                        std::size_t local_count = 1;
                        Iter1 mid = curr;
                        auto mid2 = first2;
                        ++mid2;

                        for (; local_count != diff;
                            ++local_count, ++mid, ++mid2)
                        {
                            // Note: replacing the invoke() with HPX_INVOKE()
                            // below makes gcc generate errors
                            if (!hpx::invoke(op, hpx::invoke(proj1, *mid),
                                    hpx::invoke(proj2, *mid2)))
                            {
                                break;
                            }
                        }

                        if (local_count == diff)
                        {
                            tok.cancel(i);
                        }
                    }
                });
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_find_end_t<policy_kind_t<ExPolicy>>
        sequential_find_end = sequential_find_end_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Sent1, typename Iter2, typename Sent2, typename Pred,
        typename Proj1, typename Proj2>
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter1 sequential_find_end(Iter1 first1,
        Sent1 last1, Iter2 first2, Sent2 last2, Pred&& op, Proj1&& proj1,
        Proj2&& proj2)
    {
        return sequential_find_end_t<policy_kind_t<ExPolicy>>{}(first1, last1,
            first2, last2, HPX_FORWARD(Pred, op), HPX_FORWARD(Proj1, proj1),
            HPX_FORWARD(Proj2, proj2));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename Token, typename Pred, typename Proj1,
        typename Proj2>
    HPX_HOST_DEVICE HPX_FORCEINLINE void sequential_find_end(Iter1 it,
        Iter2 first2, std::size_t base_idx, std::size_t part_size,
        std::size_t diff, Token& tok, Pred&& op, Proj1&& proj1, Proj2&& proj2)
    {
        return sequential_find_end_t<policy_kind_t<ExPolicy>>{}(it, first2,
            base_idx, part_size, diff, tok, HPX_FORWARD(Pred, op),
            HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
    }
#endif

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_find_first_of_t final
      : hpx::detail::tag_dispatch<sequential_find_first_of_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter1, typename Sent1, typename InIter2,
            typename Sent2, typename Pred, typename Proj1, typename Proj2>
        static inline constexpr InIter1 invoke_default(InIter1 first,
            Sent1 last, InIter2 s_first, Sent2 s_last, Pred&& op, Proj1&& proj1,
            Proj2&& proj2)
        {
            if (first == last)
                return first;

            util::compare_projected<Pred, Proj1, Proj2> cmp(
                HPX_FORWARD(Pred, op), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));

            for (/* */; first != last; ++first)
            {
                for (InIter2 iter = s_first; iter != s_last; ++iter)
                {
                    if (HPX_INVOKE(cmp, *first, *iter))
                    {
                        return first;
                    }
                }
            }
            return first;
        }

        template <typename FwdIter, typename FwdIter2, typename Sent2,
            typename Token, typename Pred, typename Proj1, typename Proj2>
        static inline constexpr void invoke_default(FwdIter it,
            FwdIter2 s_first, Sent2 s_last, std::size_t base_idx,
            std::size_t part_size, Token& tok, Pred&& op, Proj1&& proj1,
            Proj2&& proj2)
        {
            util::compare_projected<Pred, Proj1, Proj2> cmp(
                HPX_FORWARD(Pred, op), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));

            util::const_loop_idx_n<ExPolicy>(base_idx, it, part_size, tok,
                [cmp = HPX_MOVE(cmp), s_first, s_last, &tok](auto v,
                    std::size_t i) mutable HPX_LAMBDA_FORCEINLINE -> void {
                    for (FwdIter2 iter = s_first; iter != s_last; ++iter)
                    {
                        if (HPX_INVOKE(cmp, v, *iter))
                        {
                            // short-circuit: no need to check remaining search elements
                            tok.cancel(i);
                            return;
                        }
                    }
                });
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_find_first_of_t<policy_kind_t<ExPolicy>>
        sequential_find_first_of =
            sequential_find_first_of_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1,
        typename Sent1, typename InIter2, typename Sent2, typename Pred,
        typename Proj1, typename Proj2>
    HPX_HOST_DEVICE HPX_FORCEINLINE InIter1 sequential_find_first_of(
        InIter1 first, Sent1 last, InIter2 s_first, Sent2 s_last, Pred&& op,
        Proj1&& proj1, Proj2&& proj2)
    {
        return sequential_find_first_of_t<policy_kind_t<ExPolicy>>{}(first,
            last, s_first, s_last, HPX_FORWARD(Pred, op),
            HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename FwdIter2, typename Sent2, typename Token, typename Pred,
        typename Proj1, typename Proj2>
    HPX_HOST_DEVICE HPX_FORCEINLINE void sequential_find_first_of(FwdIter it,
        FwdIter2 s_first, Sent2 s_last, std::size_t base_idx,
        std::size_t part_size, Token& tok, Pred&& op, Proj1&& proj1,
        Proj2&& proj2)
    {
        return sequential_find_first_of_t<policy_kind_t<ExPolicy>>{}(it,
            s_first, s_last, base_idx, part_size, tok, HPX_FORWARD(Pred, op),
            HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // The last element of [first, last) for which f gives true, last if there
    // is none. The search starts at the end where the iterators allow it.
    HPX_CXX_CORE_EXPORT template <typename Iterator, typename Sentinel,
        typename F>
    constexpr Iterator sequential_find_last_helper(
        Iterator first, Sentinel last, F&& f)
    {
        auto const end = detail::advance_to_sentinel(first, last);
        if constexpr (std::bidirectional_iterator<Iterator>)
        {
            auto const rend = std::make_reverse_iterator(first);
            auto const it =
                std::find_if(std::make_reverse_iterator(end), rend, f);
            return it != rend ? std::prev(it.base()) : end;
        }
        else
        {
            auto result = end;
            for (auto it = first; it != end; ++it)
            {
                if (f(*it))
                {
                    result = it;
                }
            }
            return result;
        }
    }

    // One part of the parallel algorithms: the position of the last element f
    // gives true for goes into the token, which keeps the last one of all
    // parts. Nothing is searched if a later part has found a match already.
    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Token, typename F>
    constexpr void sequential_find_last_part_helper(std::size_t base_idx,
        FwdIter part_begin, std::size_t part_count, Token& tok, F&& f)
    {
        if (tok.was_cancelled(base_idx))
        {
            return;
        }

        std::size_t found = part_count;
        if constexpr (std::bidirectional_iterator<FwdIter>)
        {
            auto const part_end = std::next(part_begin,
                static_cast<std::iter_difference_t<FwdIter>>(part_count));
            found = static_cast<std::size_t>(std::distance(part_begin,
                sequential_find_last_helper(part_begin, part_end, f)));
        }
        else
        {
            // one pass over the part, not one more for its end
            for (std::size_t i = 0; i != part_count; (void) ++part_begin, ++i)
            {
                if (f(*part_begin))
                {
                    found = i;
                }
            }
        }

        if (found != part_count)
        {
            tok.cancel(base_idx + found);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // find_last
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_find_last_t final
      : hpx::detail::tag_dispatch<sequential_find_last_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iterator, typename Sentinel, typename T,
            typename Proj = hpx::identity>
        static constexpr Iterator invoke_default(
            Iterator first, Sentinel last, T const& val, Proj&& proj = Proj())
        {
            return sequential_find_last_helper(
                first, last, [&](auto&& v) -> bool {
                    return HPX_INVOKE(proj, HPX_FORWARD(decltype(v), v)) == val;
                });
        }

        template <typename FwdIter, typename Token, typename T, typename Proj>
        static constexpr void invoke_default(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok,
            T const& val, Proj&& proj)
        {
            sequential_find_last_part_helper(
                base_idx, part_begin, part_count, tok, [&](auto&& v) -> bool {
                    return HPX_INVOKE(proj, HPX_FORWARD(decltype(v), v)) == val;
                });
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_find_last_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::find_last;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_find_last_t<policy_kind_t<ExPolicy>>
        sequential_find_last =
            sequential_find_last_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    constexpr decltype(auto) sequential_find_last(Args&&... args)
    {
        return sequential_find_last_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Args, args)...);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // find_last_if
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_find_last_if_t final
      : hpx::detail::tag_dispatch<sequential_find_last_if_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iterator, typename Sentinel, typename Pred,
            typename Proj = hpx::identity>
        static constexpr Iterator invoke_default(
            Iterator first, Sentinel last, Pred&& pred, Proj&& proj = Proj())
        {
            return sequential_find_last_helper(
                first, last, [&](auto&& v) -> bool {
                    return HPX_INVOKE(
                        pred, HPX_INVOKE(proj, HPX_FORWARD(decltype(v), v)));
                });
        }

        template <typename FwdIter, typename Token, typename Pred,
            typename Proj>
        static constexpr void invoke_default(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok, Pred&& pred,
            Proj&& proj)
        {
            sequential_find_last_part_helper(
                base_idx, part_begin, part_count, tok, [&](auto&& v) -> bool {
                    return HPX_INVOKE(
                        pred, HPX_INVOKE(proj, HPX_FORWARD(decltype(v), v)));
                });
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_find_last_if_t<policy_kind_t<ExPolicy>>
        sequential_find_last_if =
            sequential_find_last_if_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    constexpr decltype(auto) sequential_find_last_if(Args&&... args)
    {
        return sequential_find_last_if_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Args, args)...);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // find_last_if_not
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_find_last_if_not_t final
      : hpx::detail::tag_dispatch<sequential_find_last_if_not_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iterator, typename Sentinel, typename Pred,
            typename Proj = hpx::identity>
        static constexpr Iterator invoke_default(
            Iterator first, Sentinel last, Pred&& pred, Proj&& proj = Proj())
        {
            return sequential_find_last_helper(
                first, last, [&](auto&& v) -> bool {
                    return !HPX_INVOKE(
                        pred, HPX_INVOKE(proj, HPX_FORWARD(decltype(v), v)));
                });
        }

        template <typename FwdIter, typename Token, typename Pred,
            typename Proj>
        static constexpr void invoke_default(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok, Pred&& pred,
            Proj&& proj)
        {
            sequential_find_last_part_helper(
                base_idx, part_begin, part_count, tok, [&](auto&& v) -> bool {
                    return !HPX_INVOKE(
                        pred, HPX_INVOKE(proj, HPX_FORWARD(decltype(v), v)));
                });
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_find_last_if_not_t<policy_kind_t<ExPolicy>>
        sequential_find_last_if_not =
            sequential_find_last_if_not_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    constexpr decltype(auto) sequential_find_last_if_not(Args&&... args)
    {
        return sequential_find_last_if_not_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Args, args)...);
    }
#endif
}    // namespace hpx::parallel::detail
