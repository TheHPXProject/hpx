//  Copyright (c) 2026 Mohammad Izaan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/projected.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////
    // Emit each run's first element only after its last comparison. Even
    // a value projection (e.g. string_view) may refer to that element.
    template <typename Iter, typename Sent, typename Pred, typename Proj,
        typename Emit>
    constexpr void for_each_unique(
        Iter& first, Sent last, Pred& pred, Proj& proj, Emit emit)
    {
        if (first == last)
            return;

        Iter base = first;
        if (++first != last)
        {
            using reference = std::iter_reference_t<Iter>;
            using key_type = std::invoke_result_t<Proj&, reference>;
            // A cached key must be a valid optional payload, and both
            // arguments must be usable as lvalues without consuming them.
            using value_type = std::remove_cv_t<key_type>;
            if constexpr (!std::is_reference_v<key_type> &&
                !std::is_same_v<value_type, std::nullopt_t> &&
                !std::is_same_v<value_type, std::in_place_t> &&
                std::is_invocable_v<Pred&, key_type&, key_type&> &&
                std::is_move_constructible_v<key_type> &&
                std::is_lvalue_reference_v<reference>)
            {
                std::optional<key_type> key(HPX_INVOKE(proj, *base));
                do
                {
                    key_type current = HPX_INVOKE(proj, *first);
                    if (!HPX_INVOKE(pred, *key, current))
                    {
                        // Assignment could write through a tuple of references.
                        key.emplace(HPX_MOVE(current));
                        emit(base);
                        base = first;
                    }
                } while (++first != last);
            }
            else
            {
                do
                {
                    if (!HPX_INVOKE(pred, HPX_INVOKE(proj, *base),
                            HPX_INVOKE(proj, *first)))
                    {
                        emit(base);
                        base = first;
                    }
                } while (++first != last);
            }
        }
        emit(base);
    }

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Sent,
        typename Pred, typename Proj>
    constexpr util::in_out_result<FwdIter, FwdIter> sequential_unique_result(
        FwdIter first, Sent last, Pred&& pred, Proj&& proj)
    {
        FwdIter result = first;
        for_each_unique(first, last, pred, proj, [&](FwdIter& base) {
            if (result != base)
                *result = std::ranges::iter_move(base);
            ++result;
        });
        return {HPX_MOVE(result), HPX_MOVE(first)};
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_unique_t final
      : hpx::detail::tag_dispatch<sequential_unique_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename FwdIter, typename Sent, typename Pred, typename Proj>
        static constexpr FwdIter invoke_default(
            FwdIter first, Sent last, Pred&& pred, Proj&& proj)
        {
            return sequential_unique_result(
                first, last, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj))
                .in;
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_unique_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::unique;
    };

    HPX_CXX_CORE_EXPORT template <
        typename ExPolicy = hpx::execution::sequenced_policy, typename FwdIter,
        typename Sent, typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter sequential_unique(
        FwdIter first, Sent last, Pred&& pred, Proj&& proj)
    {
        return sequential_unique_t<policy_kind_no_unseq_t<ExPolicy>>{}(
            first, last, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
    }

    ///////////////////////////////////////////////////////////////////////
    // The last element the parts of the parallel unique_copy have kept, the
    // following ones are compared with it. Its projected value is stored if
    // assigning to it can't change the element: the references of some
    // iterators are proxies (those of std::vector<bool> and of zip iterators),
    // a copy of which still refers to the element. Otherwise the element is
    // projected for each comparison if that gives a reference, and the
    // projected value is constructed anew instead of assigned if it doesn't.
    template <typename FwdIter, typename Proj>
    class last_kept_element
    {
        using projected_type =
            std::invoke_result_t<Proj&, std::iter_reference_t<FwdIter>>;
        using value_type = std::decay_t<projected_type>;

        static constexpr bool stores_value =
            std::is_trivially_copy_assignable_v<value_type>;
        static constexpr bool stores_iterator =
            !stores_value && std::is_reference_v<projected_type>;

        using stored_type = std::conditional_t<stores_value, value_type,
            std::conditional_t<stores_iterator, FwdIter,
                std::optional<value_type>>>;

        static constexpr stored_type make(
            FwdIter const& it, [[maybe_unused]] Proj& proj)
        {
            if constexpr (stores_iterator)
            {
                return it;
            }
            else
            {
                return stored_type(HPX_INVOKE(proj, *it));
            }
        }

    public:
        constexpr last_kept_element(FwdIter const& it, Proj& proj)
          : stored_(make(it, proj))
        {
        }

        // Whether pred finds the element it refers to equal to the last one
        // kept.
        template <typename Pred>
        constexpr bool matches(FwdIter const& it, Pred& pred, Proj& proj)
        {
            if constexpr (stores_value)
            {
                return HPX_INVOKE(pred, stored_, HPX_INVOKE(proj, *it));
            }
            else if constexpr (stores_iterator)
            {
                return HPX_INVOKE(
                    pred, HPX_INVOKE(proj, *stored_), HPX_INVOKE(proj, *it));
            }
            else
            {
                return HPX_INVOKE(pred, *stored_, HPX_INVOKE(proj, *it));
            }
        }

        constexpr void assign(FwdIter const& it, [[maybe_unused]] Proj& proj)
        {
            if constexpr (stores_value)
            {
                stored_ = HPX_INVOKE(proj, *it);
            }
            else if constexpr (stores_iterator)
            {
                stored_ = it;
            }
            else
            {
                stored_.emplace(HPX_INVOKE(proj, *it));
            }
        }

    private:
        stored_type stored_;
    };

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_unique_copy_t final
      : hpx::detail::tag_dispatch<sequential_unique_copy_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter,
            typename Pred, typename Proj>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, Pred&& pred, Proj&& proj,
            std::true_type)
        {
            for_each_unique(first, last, pred, proj,
                [&](InIter& base) { *dest++ = *base; });
            return util::in_out_result<InIter, OutIter>{
                HPX_MOVE(first), HPX_MOVE(dest)};
        }

        template <typename InIter, typename Sent, typename OutIter,
            typename Pred, typename Proj>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, Pred&& pred, Proj&& proj,
            std::false_type)
        {
            if (first == last)
            {
                return util::in_out_result<InIter, OutIter>{
                    HPX_MOVE(first), HPX_MOVE(dest)};
            }

            using element_type =
                typename std::iterator_traits<InIter>::value_type;
            // Project the saved element directly in each comparison. Copying
            // its projected value would reject move-only keys.
            element_type base_val = *first;
            *dest++ = base_val;
            while (++first != last)
            {
                if (!HPX_INVOKE(pred, HPX_INVOKE(proj, base_val),
                        HPX_INVOKE(proj, *first)))
                {
                    base_val = *first;
                    *dest++ = base_val;
                }
            }
            return util::in_out_result<InIter, OutIter>{
                HPX_MOVE(first), HPX_MOVE(dest)};
        }

        // The parts of the parallel unique_copy: the part_size elements
        // after the element part_begin, which the previous part copies (or
        // which is the first element). The first form counts the elements
        // of the part that unique_copy copies, the second copies them to
        // dest. Both compare the elements with the last one they keep,
        // starting with the element part_begin; as overloads may compare each
        // element with the one before it instead, both forms always take the
        // same path.
        template <typename FwdIter, typename Pred, typename Proj>
        static constexpr std::size_t invoke_default(
            FwdIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
        {
            last_kept_element<FwdIter, std::remove_reference_t<Proj>> last_kept(
                part_begin, proj);
            std::size_t count = 0;
            for (/**/; part_size != 0; --part_size)
            {
                ++part_begin;
                if (!last_kept.matches(part_begin, pred, proj))
                {
                    last_kept.assign(part_begin, proj);
                    ++count;
                }
            }
            return count;
        }

        template <typename FwdIter, typename OutIter, typename Pred,
            typename Proj>
        static constexpr OutIter invoke_default(FwdIter part_begin,
            std::size_t part_size, OutIter dest, Pred&& pred, Proj&& proj)
        {
            last_kept_element<FwdIter, std::remove_reference_t<Proj>> last_kept(
                part_begin, proj);
            for (/**/; part_size != 0; --part_size)
            {
                ++part_begin;
                if (!last_kept.matches(part_begin, pred, proj))
                {
                    *dest++ = *part_begin;
                    last_kept.assign(part_begin, proj);
                }
            }
            return dest;
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_unique_copy_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::unique;
    };

    HPX_CXX_CORE_EXPORT template <
        typename ExPolicy = hpx::execution::sequenced_policy, typename InIter,
        typename Sent, typename OutIter, typename Pred, typename Proj,
        typename IsForwardIter>
    HPX_HOST_DEVICE HPX_FORCEINLINE util::in_out_result<InIter, OutIter>
    sequential_unique_copy(InIter first, Sent last, OutIter dest, Pred&& pred,
        Proj&& proj, IsForwardIter is_fwd)
    {
        return sequential_unique_copy_t<policy_kind_no_unseq_t<ExPolicy>>{}(
            first, last, dest, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj),
            is_fwd);
    }

    HPX_CXX_CORE_EXPORT template <
        typename ExPolicy = hpx::execution::sequenced_policy, typename FwdIter,
        typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::size_t sequential_unique_copy(
        FwdIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
    {
        return sequential_unique_copy_t<policy_kind_no_unseq_t<ExPolicy>>{}(
            part_begin, part_size, HPX_FORWARD(Pred, pred),
            HPX_FORWARD(Proj, proj));
    }

    HPX_CXX_CORE_EXPORT template <
        typename ExPolicy = hpx::execution::sequenced_policy, typename FwdIter,
        typename OutIter, typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE OutIter sequential_unique_copy(
        FwdIter part_begin, std::size_t part_size, OutIter dest, Pred&& pred,
        Proj&& proj)
    {
        return sequential_unique_copy_t<policy_kind_no_unseq_t<ExPolicy>>{}(
            part_begin, part_size, dest, HPX_FORWARD(Pred, pred),
            HPX_FORWARD(Proj, proj));
    }

    ///////////////////////////////////////////////////////////////////////////
    // Whether the parallel unique_copy compares the elements twice: step 1
    // counts the elements each part keeps, step 3 compares them again as it
    // copies them. That needs no buffer, and with the vector kernels a
    // second comparison is cheaper than storing and loading flags. It is
    // done only for predicates known to compare the projected values of type
    // T with == (hpx::traits::is_equality_predicate, which users can
    // specialize) and projections without side effects (identities, see
    // hpx::traits::is_identity_projection, and data members). For any other
    // predicate step 1 stores whether it keeps each element
    // (unique_copy_flags), and step 3 copies by these flags, so that the
    // predicate is called once per element.
    template <typename Pred, typename Proj, typename T>
    inline constexpr bool unique_copy_compares_twice_v =
        hpx::traits::is_equality_predicate_v<Pred, T> &&
        (hpx::traits::is_identity_projection_v<Proj> ||
            std::is_member_object_pointer_v<std::decay_t<Proj>>);

    // The flags of the parallel unique_copy for predicates that are called
    // once per element (see unique_copy_compares_twice_v): bit i says
    // whether the element i + 1 of the range is kept, so a part of the scan
    // (the part_size elements after part_begin) has the bits offset to
    // offset + part_size - 1, with offset the position of part_begin. A part
    // writes the words of its own bits; its first and its last word may hold
    // bits of the neighboring parts too, these are accessed atomically.
    class unique_copy_flags
    {
    public:
        unique_copy_flags() = default;

        explicit unique_copy_flags(std::size_t const count)
          : words_(new std::uint64_t[count / 64 + 1]())
        {
        }

        // Stores whether each element of the part is kept (as the scalar
        // part forms of sequential_unique_copy_t decide it), returns the
        // number of kept ones.
        template <typename FwdIter, typename Pred, typename Proj>
        std::size_t store(FwdIter part_begin, std::size_t const part_size,
            std::size_t const offset, Pred& pred, Proj& proj) const
        {
            if (part_size == 0)
            {
                return 0;
            }

            std::size_t const first_word = offset / 64;
            std::size_t const last_word = (offset + part_size - 1) / 64;

            last_kept_element<FwdIter, std::remove_reference_t<Proj>> last_kept(
                part_begin, proj);
            std::size_t kept = 0;
            std::uint64_t bits = 0;
            for (std::size_t i = 0; i != part_size; ++i)
            {
                std::size_t const bit = offset + i;
                ++part_begin;
                if (!last_kept.matches(part_begin, pred, proj))
                {
                    bits |= std::uint64_t(1) << (bit % 64);
                    last_kept.assign(part_begin, proj);
                    ++kept;
                }
                if (bit % 64 == 63 || i + 1 == part_size)
                {
                    std::size_t const word = bit / 64;
                    store_word(
                        word, bits, word == first_word || word == last_word);
                    bits = 0;
                }
            }
            return kept;
        }

        // Copies the kept elements of the part (see store) to dest.
        template <typename FwdIter, typename OutIter>
        OutIter copy(FwdIter part_begin, std::size_t const part_size,
            std::size_t const offset, OutIter dest) const
        {
            if (part_size == 0)
            {
                return dest;
            }

            std::size_t const first_word = offset / 64;
            std::size_t const last_word = (offset + part_size - 1) / 64;

            std::uint64_t bits = 0;
            for (std::size_t i = 0; i != part_size; ++i)
            {
                std::size_t const bit = offset + i;
                if (i == 0 || bit % 64 == 0)
                {
                    std::size_t const word = bit / 64;
                    bits = load_word(
                        word, word == first_word || word == last_word);
                }
                ++part_begin;
                if (((bits >> (bit % 64)) & 1) != 0)
                {
                    *dest++ = *part_begin;
                }
            }
            return dest;
        }

    private:
        void store_word(std::size_t const word, std::uint64_t const bits,
            bool const shared) const
        {
            if (shared)
            {
                hpx::atomic_ref<std::uint64_t>(words_.get()[word])
                    .fetch_or(bits, std::memory_order_relaxed);
            }
            else
            {
                words_.get()[word] = bits;
            }
        }

        std::uint64_t load_word(std::size_t const word, bool const shared) const
        {
            if (shared)
            {
                return hpx::atomic_ref<std::uint64_t>(words_.get()[word])
                    .load(std::memory_order_relaxed);
            }
            return words_.get()[word];
        }

        std::shared_ptr<std::uint64_t[]> words_;
    };

}    // namespace hpx::parallel::detail
