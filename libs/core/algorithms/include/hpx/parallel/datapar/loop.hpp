//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::parallel::util {

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        ///////////////////////////////////////////////////////////////////////
        // Helper class to repeatedly call a function starting from a given
        // iterator position.
        HPX_CXX_CORE_EXPORT template <typename Iterator, typename Packs,
            bool IsConst = false>
        struct datapar_loop
        {
            using iterator_type = std::decay_t<Iterator>;
            using value_type = std::iterator_traits<iterator_type>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            template <typename Begin, typename End, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr Begin call(
                Begin first, End last, F&& f)
            {
                constexpr bool is_loadable = iterator_datapar_loadable_v<Begin>;
                constexpr bool datapar_compatible =
                    iterator_datapar_compatible_v<Begin,
                        typename Packs::backend>;

                if constexpr (is_loadable && datapar_compatible &&
                    Packs::lanes != 1)
                {
                    using step = datapar_loop_step<Begin, Packs, IsConst>;
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;

                    // at most size - 1 single elements reach the alignment
                    // of a pack, zipped ranges that are aligned differently
                    // never reach it
                    for (std::size_t i = 1;
                        i < size && first != last && !is_pack_aligned<V>(first);
                        ++i)
                    {
                        step::call1(f, first);
                    }

                    End lastV = first;

                    // at least `size` elements remain
                    if (static_cast<std::size_t>(last - first) >= size)
                    {
                        lastV = last - (size - 1);
                    }

                    // (first may be last here, which can't be dereferenced)
                    if (first < lastV && is_pack_aligned<V>(first))
                    {
                        while (first < lastV)
                        {
                            step::callv(f, first);
                        }
                    }
                    else
                    {
                        while (first < lastV)
                        {
                            step::callu(f, first);
                        }
                    }
                }
                else if constexpr (datapar_compatible && Packs::lanes != 1)
                {
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;
                    End lastV = first;

                    // at least `size` elements remain
                    if (static_cast<std::size_t>(last - first) >= size)
                    {
                        lastV = last - (size - 1);
                    }

                    while (first < lastV)
                    {
                        datapar_loop_step<Begin, Packs, IsConst>::calls(
                            f, first);
                    }
                }

                while (first != last)
                {
                    datapar_loop_step<Begin, Packs, IsConst>::call1(f, first);
                }

                return first;
            }

            template <typename Begin, typename End, typename CancelToken,
                typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr Begin call(
                Begin first, End last, CancelToken& tok, F&& f)
            {
                // check at the start of a partition only
                if (tok.was_cancelled())
                    return first;

                return call(first, last, HPX_FORWARD(F, f));
            }
        };

        ///////////////////////////////////////////////////////////////////////
        // Helper class to repeatedly call a function starting from a given
        // iterator position till the predicate returns true.
        HPX_CXX_CORE_EXPORT template <typename Iterator, typename Packs>
        struct datapar_loop_pred
        {
            using iterator_type = std::decay_t<Iterator>;
            using value_type = std::iterator_traits<iterator_type>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            template <typename Begin, typename End, typename Pred>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr Begin call(
                Begin first, End last, Pred&& pred)
            {
                constexpr bool is_loadable = iterator_datapar_loadable_v<Begin>;
                constexpr bool datapar_compatible =
                    iterator_datapar_compatible_v<Begin,
                        typename Packs::backend>;

                if constexpr (is_loadable && datapar_compatible &&
                    Packs::lanes != 1)
                {
                    using step = datapar_loop_pred_step<Begin, Packs>;
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;

                    // at most size - 1 single elements reach the alignment
                    // of a pack, zipped ranges that are aligned differently
                    // never reach it
                    for (std::size_t i = 1;
                        i < size && first != last && !is_pack_aligned<V>(first);
                        ++i)
                    {
                        if (step::call1(pred, first) != -1)
                        {
                            return first;
                        }
                        ++first;
                    }

                    End lastV = first;

                    // at least `size` elements remain
                    if (static_cast<std::size_t>(last - first) >= size)
                    {
                        lastV = last - (size - 1);
                    }

                    bool const aligned =
                        first < lastV && is_pack_aligned<V>(first);
                    while (first < lastV)
                    {
                        int const offset = aligned ? step::callv(pred, first) :
                                                     step::callu(pred, first);
                        if (offset != -1)
                        {
                            std::advance(first, offset);
                            return first;
                        }
                        std::advance(first, size);
                    }
                }

                while (first != last)
                {
                    if (datapar_loop_pred_step<Begin, Packs>::call1(
                            pred, first) != -1)
                        return first;
                    ++first;
                }

                return first;
            }
        };

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename Iterator, typename Packs>
        struct datapar_loop_ind
        {
            using iterator_type = std::decay_t<Iterator>;
            using value_type = std::iterator_traits<iterator_type>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            template <typename Begin, typename End, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr Begin call(
                Begin first, End last, F&& f)
            {
                constexpr bool is_loadable = iterator_datapar_loadable_v<Begin>;
                constexpr bool datapar_compatible =
                    iterator_datapar_compatible_v<Begin,
                        typename Packs::backend>;

                if constexpr (is_loadable && datapar_compatible &&
                    Packs::lanes != 1)
                {
                    using step = datapar_loop_step_ind<Begin, Packs>;
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;

                    // at most size - 1 single elements reach the alignment
                    // of a pack, zipped ranges that are aligned differently
                    // never reach it
                    for (std::size_t i = 1;
                        i < size && first != last && !is_pack_aligned<V>(first);
                        ++i)
                    {
                        step::call1(f, first);
                    }

                    End lastV = first;

                    // at least `size` elements remain
                    if (static_cast<std::size_t>(last - first) >= size)
                    {
                        lastV = last - (size - 1);
                    }

                    // (first may be last here, which can't be dereferenced)
                    if (first < lastV && is_pack_aligned<V>(first))
                    {
                        while (first < lastV)
                        {
                            step::callv(f, first);
                        }
                    }
                    else
                    {
                        while (first < lastV)
                        {
                            step::callu(f, first);
                        }
                    }
                }
                else if constexpr (datapar_compatible && Packs::lanes != 1)
                {
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;
                    End lastV = first;

                    // at least `size` elements remain
                    if (static_cast<std::size_t>(last - first) >= size)
                    {
                        lastV = last - (size - 1);
                    }

                    while (first < lastV)
                    {
                        datapar_loop_step_ind<Begin, Packs>::calls(f, first);
                    }
                }

                while (first != last)
                {
                    datapar_loop_step_ind<Begin, Packs>::call1(f, first);
                }

                return first;
            }
        };

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename Packs>
        struct datapar_loop2
        {
            template <typename InIter1, typename InIter2, typename F>
                requires(iterators_datapar_compatible_v<InIter1, InIter2,
                             typename Packs::backend> &&
                    iterator_datapar_compatible_v<InIter1,
                        typename Packs::backend> &&
                    iterator_datapar_compatible_v<InIter2,
                        typename Packs::backend>)
            HPX_HOST_DEVICE
                HPX_FORCEINLINE static constexpr std::pair<InIter1, InIter2>
                call(InIter1 it1, InIter1 last1, InIter2 it2, F&& f)
            {
                constexpr bool datapar_compatible =
                    iterator_datapar_compatible_v<InIter1,
                        typename Packs::backend> &&
                    iterator_datapar_compatible_v<InIter2,
                        typename Packs::backend>;

                if constexpr (datapar_compatible && Packs::lanes != 1)
                {
                    using iterator_type = std::decay_t<InIter1>;
                    using value_type =
                        std::iterator_traits<iterator_type>::value_type;

                    using V = traits::datapar_pack_t<Packs, value_type>;
                    using value_type2 =
                        std::iterator_traits<std::decay_t<InIter2>>::value_type;
                    using V2 = traits::datapar_pack_t<Packs, value_type2>;

                    constexpr std::size_t size = traits::vector_pack_size_v<V>;
                    static_assert(size == traits::vector_pack_size_v<V2>,
                        "both input packs must have the same lane count");

                    while (it1 != last1 && !is_pack_aligned<V>(it1))
                    {
                        datapar_loop_step2_ind<InIter1, InIter2, Packs>::call1(
                            f, it1, it2);
                    }

                    // one-time check: vectorize only if it2 is also aligned now
                    if (is_pack_aligned<V2>(it2))
                    {
                        // empty vector range by default
                        InIter1 last1V = it1;
                        if (static_cast<std::size_t>(last1 - it1) >= size)
                            last1V = last1 - (size - 1);

                        while (it1 < last1V)
                        {
                            datapar_loop_step2_ind<InIter1, InIter2,
                                Packs>::callv(f, it1, it2);
                        }
                    }
                }

                while (it1 != last1)
                {
                    datapar_loop_step2_ind<InIter1, InIter2, Packs>::call1(
                        f, it1, it2);
                }

                return std::make_pair(HPX_MOVE(it1), HPX_MOVE(it2));
            }
        };

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename Iterator, typename Packs,
            bool IsConst = false, typename Enable = void>
        struct datapar_loop_n;

        template <typename Iterator, typename Packs, bool IsConst>
        struct datapar_loop_n<Iterator, Packs, IsConst,
            std::enable_if_t<hpx::traits::is_iterator_v<Iterator>>>
        {
            using iterator_type = std::decay_t<Iterator>;
            using value_type = std::iterator_traits<iterator_type>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            template <typename InIter, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr InIter call(
                InIter first, std::size_t count, F&& f)
            {
                constexpr bool is_loadable =
                    iterator_datapar_loadable_v<InIter>;
                constexpr bool datapar_compatible =
                    iterator_datapar_compatible_v<InIter,
                        typename Packs::backend>;

                std::size_t len = count;
                if constexpr (is_loadable && datapar_compatible &&
                    Packs::lanes != 1)
                {
                    using step = datapar_loop_step<InIter, Packs, IsConst>;
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;

                    // at most size - 1 single elements reach the alignment
                    // of a pack, zipped ranges that are aligned differently
                    // never reach it
                    for (std::size_t i = 1; i < size && len != 0 &&
                        !detail::is_pack_aligned<V>(first);
                        (void) ++i, --len)
                    {
                        step::call1(f, first);
                    }

                    // (first may be the end here, which can't be
                    // dereferenced)
                    if (len >= size && detail::is_pack_aligned<V>(first))
                    {
                        for (/* */; len >= size; len -= size)
                        {
                            step::callv(f, first);
                        }
                    }
                    else
                    {
                        for (/* */; len >= size; len -= size)
                        {
                            step::callu(f, first);
                        }
                    }
                }
                else if constexpr (datapar_compatible && Packs::lanes != 1)
                {
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;
                    for (/* */; len >= size; len -= size)
                    {
                        datapar_loop_step<InIter, Packs, IsConst>::calls(
                            f, first);
                    }
                }

                for (/* */; len != 0; --len)
                {
                    datapar_loop_step<InIter, Packs, IsConst>::call1(f, first);
                }

                return first;
            }

            template <typename InIter, typename CancelToken, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr InIter call(
                InIter first, std::size_t count, CancelToken& tok, F&& f)
            {
                // check at the start of a partition only
                if (tok.was_cancelled())
                    return first;

                return call(first, count, HPX_FORWARD(F, f));
            }
        };

        template <typename I, typename Packs, bool IsConst>
        struct datapar_loop_n<I, Packs, IsConst,
            std::enable_if_t<std::is_integral_v<I>>>
        {
            using V = traits::datapar_pack_t<Packs, I>;

            template <typename Iter, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr Iter call(
                Iter first, std::size_t const count, F&& f)
            {
                // the indices themselves are the values of the packs (an
                // integral type is not an iterator)
                constexpr bool datapar_compatible =
                    hpx::parallel::detail::is_vectorizable_value_type_v<I,
                        typename Packs::backend>;

                std::size_t len = count;
                if constexpr (datapar_compatible && Packs::lanes != 1)
                {
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;
                    for (/* */; len >= size; len -= size)
                    {
                        datapar_loop_step<I, Packs, true>::callv(f, first);
                    }
                }

                for (/* */; len != 0; --len)
                {
                    datapar_loop_step<I, Packs, true>::call1(f, first);
                }

                return first;
            }

            template <typename Iter, typename CancelToken, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr Iter call(
                Iter first, std::size_t count, CancelToken& tok, F&& f)
            {
                // check at the start of a partition only
                if (tok.was_cancelled())
                    return first;

                return call(first, count, HPX_FORWARD(F, f));
            }
        };

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename Iterator, typename Packs>
        struct datapar_loop_n_ind
        {
            using iterator_type = std::decay_t<Iterator>;
            using value_type = std::iterator_traits<iterator_type>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            template <typename InIter, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr InIter call(
                InIter first, std::size_t count, F&& f)
            {
                constexpr bool is_loadable =
                    iterator_datapar_loadable_v<InIter>;
                constexpr bool datapar_compatible =
                    iterator_datapar_compatible_v<InIter,
                        typename Packs::backend>;

                std::size_t len = count;
                if constexpr (is_loadable && datapar_compatible &&
                    Packs::lanes != 1)
                {
                    using step = datapar_loop_step_ind<InIter, Packs>;
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;

                    // at most size - 1 single elements reach the alignment
                    // of a pack, zipped ranges that are aligned differently
                    // never reach it
                    for (std::size_t i = 1; i < size && len != 0 &&
                        !detail::is_pack_aligned<V>(first);
                        (void) ++i, --len)
                    {
                        step::call1(f, first);
                    }

                    // (first may be the end here, which can't be
                    // dereferenced)
                    if (len >= size && detail::is_pack_aligned<V>(first))
                    {
                        for (/* */; len >= size; len -= size)
                        {
                            step::callv(f, first);
                        }
                    }
                    else
                    {
                        for (/* */; len >= size; len -= size)
                        {
                            step::callu(f, first);
                        }
                    }
                }
                else if constexpr (datapar_compatible && Packs::lanes != 1)
                {
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;
                    for (/* */; len >= size; len -= size)
                    {
                        datapar_loop_step_ind<InIter, Packs>::calls(f, first);
                    }
                }

                for (/* */; len != 0; --len)
                {
                    datapar_loop_step_ind<InIter, Packs>::call1(f, first);
                }

                return first;
            }
        };

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename Iterator, typename Packs,
            bool IsConst = false>
        struct datapar_loop_idx_n
        {
            using iterator_type = std::decay_t<Iterator>;
            using value_type = std::iterator_traits<iterator_type>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            template <typename Iter, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr Iter call(
                std::size_t base_idx, Iter it, std::size_t const count, F&& f)
            {
                constexpr bool is_loadable = iterator_datapar_loadable_v<Iter>;
                constexpr bool datapar_compatible =
                    iterator_datapar_compatible_v<Iter,
                        typename Packs::backend>;

                std::size_t len = count;
                if constexpr (is_loadable && datapar_compatible &&
                    Packs::lanes != 1)
                {
                    using step = datapar_loop_idx_step<Iter, Packs, IsConst>;
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;

                    // at most size - 1 single elements reach the alignment
                    // of a pack, zipped ranges that are aligned differently
                    // never reach it
                    for (std::size_t i = 1;
                        i < size && len != 0 && !detail::is_pack_aligned<V>(it);
                        (void) ++i, --len)
                    {
                        step::call1(f, it, base_idx);
                        ++it;
                        ++base_idx;
                    }

                    bool const aligned =
                        len >= size && detail::is_pack_aligned<V>(it);
                    for (/* */; len >= size; len -= size)
                    {
                        if (aligned)
                        {
                            step::callv(f, it, base_idx);
                        }
                        else
                        {
                            step::callu(f, it, base_idx);
                        }
                        std::advance(it, size);
                        base_idx += size;
                    }
                }

                for (/* */; len != 0; --len)
                {
                    datapar_loop_idx_step<Iter, Packs, IsConst>::call1(
                        f, it, base_idx);
                    ++it;
                    ++base_idx;
                }

                return it;
            }

            template <typename Iter, typename CancelToken, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr Iter call(
                std::size_t base_idx, Iter it, std::size_t count,
                CancelToken& tok, F&& f)
            {
                if (tok.was_cancelled(base_idx))
                    return it;

                return call(base_idx, it, count, HPX_FORWARD(F, f));
            }
        };

        ///////////////////////////////////////////////////////////////////////
        // Calls f with the elements of [it, it + count) in order, as packs
        // where it can (single elements up to the alignment of a pack and
        // after the last full pack), until f finds an element: f returns the
        // mask of the lanes it finds. Returns the position of the first
        // element found relative to it, count if f found none. The elements
        // are only read. The loop asks only whether f found a lane; the lane
        // is looked up once, after the loop. f is called from one place for
        // the packs: the loads are aligned where the range reached the
        // alignment, and an unaligned load of aligned data costs the same.
        HPX_CXX_CORE_EXPORT template <typename Iterator, typename Packs>
        struct datapar_const_loop_find_n
        {
            using iterator_type = std::decay_t<Iterator>;
            using value_type = std::iterator_traits<iterator_type>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value_type, 1>;
            using V = traits::datapar_pack_t<Packs, value_type>;

            template <typename Iter, typename F>
            HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr std::size_t call(
                Iter it, std::size_t const count, F&& f)
            {
                constexpr bool is_loadable = iterator_datapar_loadable_v<Iter>;
                constexpr bool datapar_compatible =
                    iterator_datapar_compatible_v<Iter,
                        typename Packs::backend>;

                std::size_t pos = 0;
                if constexpr (is_loadable && datapar_compatible &&
                    Packs::lanes != 1)
                {
                    constexpr std::size_t size = traits::vector_pack_size_v<V>;

                    // at most size - 1 single elements reach the alignment
                    // of a pack, zipped ranges that are aligned differently
                    // never reach it
                    for (std::size_t i = 1; i < size && pos != count &&
                        !detail::is_pack_aligned<V>(it);
                        ++i)
                    {
                        V1 const tmp(
                            traits::vector_pack_load<V1, value_type>::unaligned(
                                it));
                        if (traits::any_of(HPX_INVOKE(f, tmp)))
                        {
                            return pos;
                        }
                        ++it;
                        ++pos;
                    }

                    for (/* */; count - pos >= size; pos += size)
                    {
                        V const tmp(
                            traits::vector_pack_load<V, value_type>::unaligned(
                                it));
                        auto const found = HPX_INVOKE(f, tmp);
                        if (traits::any_of(found))
                        {
                            return pos +
                                static_cast<std::size_t>(
                                    traits::find_first_of(found));
                        }
                        std::advance(it, size);
                    }
                }

                for (/* */; pos != count; ++pos)
                {
                    V1 const tmp(
                        traits::vector_pack_load<V1, value_type>::unaligned(
                            it));
                    if (traits::any_of(HPX_INVOKE(f, tmp)))
                    {
                        return pos;
                    }
                    ++it;
                }
                return count;
            }
        };
    }    // namespace detail

    // const_loop_find_n for the vectorpack policies: f gets packs
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr std::size_t hpx_invoke(
        hpx::parallel::util::const_loop_find_n_t<ExPolicy>, Iter it,
        std::size_t count, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return detail::datapar_const_loop_find_n<Iter, packs>::call(
            it, count, HPX_FORWARD(F, f));
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Begin,
        typename End, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Begin hpx_invoke(
        hpx::parallel::util::loop_t, ExPolicy&&, Begin begin, End end, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return detail::datapar_loop<Begin, packs>::call(
            begin, end, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Begin,
        typename End, typename CancelToken, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Begin hpx_invoke(
        hpx::parallel::util::loop_t, ExPolicy&&, Begin begin, End end,
        CancelToken& tok, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return detail::datapar_loop<Begin, packs>::call(
            begin, end, tok, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Begin,
        typename End, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Begin hpx_invoke(
        hpx::parallel::util::const_loop_t, ExPolicy&&, Begin begin, End end,
        F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return detail::datapar_loop<Begin, packs, true>::call(
            begin, end, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Begin,
        typename End, typename CancelToken, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Begin hpx_invoke(
        hpx::parallel::util::const_loop_t, ExPolicy&&, Begin begin, End end,
        CancelToken& tok, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return detail::datapar_loop<Begin, packs, true>::call(
            begin, end, tok, HPX_FORWARD(F, f));
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Begin,
        typename End, typename Pred>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Begin hpx_invoke(
        hpx::parallel::util::loop_pred_t<ExPolicy>, Begin first, End end,
        Pred&& pred)
    {
        constexpr bool datapar_compatible =
            detail::iterator_datapar_compatible_v<Begin,
                traits::policy_datapar_backend_t<ExPolicy>>;

        if constexpr (datapar_compatible)
        {
            using packs = traits::policy_datapar_packs_t<ExPolicy>;
            return hpx::parallel::util::detail::datapar_loop_pred<Begin,
                packs>::call(first, end, HPX_FORWARD(Pred, pred));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));

            return loop_pred<base_policy_type>(
                first, end, HPX_FORWARD(Pred, pred));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Begin,
        typename End, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Begin hpx_invoke(
        hpx::parallel::util::loop_ind_t<ExPolicy>, Begin begin, End end, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return detail::datapar_loop_ind<Begin, packs>::call(
            begin, end, HPX_FORWARD(F, f));
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE std::pair<Iter1, Iter2> hpx_invoke(
        hpx::parallel::util::loop2_t<ExPolicy>, Iter1 first1, Iter1 last1,
        Iter2 first2, F&& f)
    {
        if constexpr (detail::iterator_datapar_compatible_v<Iter1,
                          traits::policy_datapar_backend_t<ExPolicy>> &&
            detail::iterator_datapar_compatible_v<Iter2,
                traits::policy_datapar_backend_t<ExPolicy>>)
        {
            using packs = traits::policy_datapar_packs_t<ExPolicy>;
            return detail::datapar_loop2<packs>::call(
                first1, last1, first2, HPX_FORWARD(F, f));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));

            return loop2<base_policy_type>(
                first1, last1, first2, HPX_FORWARD(F, f));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::loop_n_t<ExPolicy>, Iter it, std::size_t count,
        F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_n<Iter, packs>::call(
            it, count, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename CancelToken, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::loop_n_t<ExPolicy>, Iter it, std::size_t count,
        CancelToken& tok, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_n<Iter, packs>::call(
            it, count, tok, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::const_loop_n_t<ExPolicy>, Iter it,
        std::size_t count, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_n<Iter, packs,
            true>::call(it, count, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename CancelToken, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::const_loop_n_t<ExPolicy>, Iter it,
        std::size_t count, CancelToken& tok, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_n<Iter, packs,
            true>::call(it, count, tok, HPX_FORWARD(F, f));
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::loop_n_ind_t<ExPolicy>, Iter it, std::size_t count,
        F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_n_ind<Iter,
            packs>::call(it, count, HPX_FORWARD(F, f));
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::loop_idx_n_t<ExPolicy>, std::size_t base_idx,
        Iter it, std::size_t count, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_idx_n<Iter,
            packs>::call(base_idx, it, count, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename CancelToken, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::loop_idx_n_t<ExPolicy>, std::size_t base_idx,
        Iter it, std::size_t count, CancelToken& tok, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_idx_n<Iter,
            packs>::call(base_idx, it, count, tok, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::const_loop_idx_n_t<ExPolicy>, std::size_t base_idx,
        Iter it, std::size_t count, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_idx_n<Iter, packs,
            true>::call(base_idx, it, count, HPX_FORWARD(F, f));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename CancelToken, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iter hpx_invoke(
        hpx::parallel::util::const_loop_idx_n_t<ExPolicy>, std::size_t base_idx,
        Iter it, std::size_t count, CancelToken& tok, F&& f)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        return hpx::parallel::util::detail::datapar_loop_idx_n<Iter, packs,
            true>::call(base_idx, it, count, tok, HPX_FORWARD(F, f));
    }
}    // namespace hpx::parallel::util

#endif
