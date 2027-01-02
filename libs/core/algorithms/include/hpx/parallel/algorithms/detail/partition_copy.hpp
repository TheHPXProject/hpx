//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/parallel/algorithms/detail/count.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/transfer.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // Whether OutIter is one of the insert iterators of the standard library
    // (they insert values into their container).
    HPX_CXX_CORE_EXPORT template <typename OutIter>
    inline constexpr bool partition_copy_inserts_v = false;

    template <typename Container>
    inline constexpr bool
        partition_copy_inserts_v<std::back_insert_iterator<Container>> = true;

    template <typename Container>
    inline constexpr bool
        partition_copy_inserts_v<std::front_insert_iterator<Container>> = true;

    template <typename Container>
    inline constexpr bool
        partition_copy_inserts_v<std::insert_iterator<Container>> = true;

    // The type of the elements an output iterator writes (that of the
    // container of an insert iterator), void if it doesn't say.
    HPX_CXX_CORE_EXPORT template <typename OutIter>
    constexpr auto partition_copy_output_value() noexcept
    {
        if constexpr (partition_copy_inserts_v<OutIter>)
        {
            return std::type_identity<
                typename OutIter::container_type::value_type>{};
        }
        else if constexpr (requires {
                               typename std::iterator_traits<
                                   OutIter>::value_type;
                           })
        {
            return std::type_identity<
                typename std::iterator_traits<OutIter>::value_type>{};
        }
        else
        {
            return std::type_identity<void>{};
        }
    }

    // Whether writing a copy of an element of type T to OutIter gives the same
    // result as writing the element itself: the output assigns to objects of
    // its value type (the container of a standard insert iterator, or the object the
    // output refers to: not a proxy, which could keep the address it is
    // given), and takes values of type T or arithmetic values (an output that
    // binds to what it is given, as one of std::reference_wrapper does, would
    // refer to the copy).
    HPX_CXX_CORE_EXPORT template <typename T, typename OutIter>
    constexpr bool partition_copy_output_takes_values() noexcept
    {
        using output_value =
            typename decltype(partition_copy_output_value<OutIter>())::type;
        // (a void value type, as of std::ostream_iterator, stays void)
        if constexpr (partition_copy_inserts_v<OutIter> ||
            std::is_same_v<std::iter_reference_t<OutIter>,
                std::add_lvalue_reference_t<output_value>>)
        {
            return std::is_same_v<std::remove_cv_t<output_value>, T> ||
                (std::is_arithmetic_v<T> && std::is_arithmetic_v<output_value>);
        }
        else
        {
            return false;
        }
    }

    // Whether partition_copy copies the elements of a range of Iter to OutIter1
    // and OutIter2 in blocks (see below): small elements that are contiguous
    // and can be copied through buffers without side effects (trivially, from
    // the input's references as well: a mutable reference can select another
    // assignment than the buffers' const ones), to outputs that take their
    // values.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename OutIter1,
        typename OutIter2>
    constexpr bool partition_copy_in_blocks() noexcept
    {
        // (nested, the value type is named only for contiguous iterators)
        if constexpr (hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            return !std::is_volatile_v<
                       std::remove_reference_t<std::iter_reference_t<Iter>>> &&
                std::is_trivially_copyable_v<value_type> &&
                std::is_trivially_default_constructible_v<value_type> &&
                std::is_trivially_copy_assignable_v<value_type> &&
                std::is_trivially_assignable_v<value_type&,
                    std::iter_reference_t<Iter>> &&
                sizeof(value_type) <= 16 &&
                partition_copy_output_takes_values<value_type, OutIter1>() &&
                partition_copy_output_takes_values<value_type, OutIter2>();
        }
        else
        {
            return false;
        }
    }

    inline constexpr std::size_t partition_copy_block_size = 64;

    // Copies the count elements starting at first (not more than a block):
    // element i to dest_true if is_true(i, first[i]), else to dest_false.
    // Each element is written to both buffers and advances the end of one, a
    // branch would be mispredicted for every second element of unordered data.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename OutIter1,
        typename OutIter2, typename F>
    HPX_FORCEINLINE void partition_copy_block(Iter first,
        std::size_t const count, OutIter1& dest_true, OutIter2& dest_false,
        F&& is_true)
    {
        using value_type = std::iter_value_t<Iter>;
        std::array<value_type, partition_copy_block_size> buffer_true;
        std::array<value_type, partition_copy_block_size> buffer_false;

        std::size_t true_count = 0;
        for (std::size_t i = 0; i != count; ++i)
        {
            bool const result = is_true(i, first[i]);
            // (assigned from a const reference: the trivial copy assignment,
            // not an assignment template a mutable reference might select)
            value_type const& value = first[i];
            buffer_true[true_count] = value;
            buffer_false[i - true_count] = value;
            true_count += result;
        }
        auto const* const trues = buffer_true.data();
        auto const* const falses = buffer_false.data();
        dest_true = util::copy(trues, trues + true_count, dest_true).out;
        dest_false =
            util::copy(falses, falses + (count - true_count), dest_false).out;
    }

    // The results for a whole block as the bits of an integer, element i as
    // bit i.
    HPX_FORCEINLINE std::uint64_t partition_copy_result_bits(
        std::array<bool, partition_copy_block_size> const& results) noexcept
    {
        std::uint64_t bits = 0;
        if constexpr (sizeof(bool) == 1 &&
            std::endian::native == std::endian::little)
        {
            // collect the bits of eight results at a time with a
            // multiplication
            for (std::size_t i = 0; i != partition_copy_block_size; i += 8)
            {
                std::uint64_t bytes;
                std::memcpy(&bytes, results.data() + i, sizeof(bytes));
                bits |= ((bytes * 0x0102040810204080ull) >> 56) << i;
            }
        }
        else
        {
            for (std::size_t i = 0; i != partition_copy_block_size; ++i)
            {
                bits |= static_cast<std::uint64_t>(results[i]) << i;
            }
        }
        return bits;
    }

    // Copies a whole block: the runs of elements to major, the few elements
    // between them, given by the bits set in rare, to minor.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename OutIter1,
        typename OutIter2>
    HPX_FORCEINLINE void partition_copy_runs(
        Iter first, std::uint64_t rare, OutIter1& major, OutIter2& minor)
    {
        std::size_t begin = 0;
        for (/**/; rare != 0; rare &= rare - 1)
        {
            auto const i = static_cast<std::size_t>(std::countr_zero(rare));
            major = util::copy(first + begin, first + i, major).out;
            *minor++ = first[i];
            begin = i + 1;
        }
        auto const block_end = first + partition_copy_block_size;
        major = util::copy(first + begin, block_end, major).out;
    }

    // Copies a whole block with true_count true results if all but max_rare of
    // the results are equal, returns false otherwise. bits() returns the
    // results (see partition_copy_result_bits). On data whose results are
    // easy to predict most blocks are like that, and a loop with a branch would
    // be faster for them than one without (partition_copy_block).
    HPX_CXX_CORE_EXPORT template <std::size_t max_rare, typename Iter,
        typename OutIter1, typename OutIter2, typename Bits>
    HPX_FORCEINLINE bool partition_copy_even_block(Iter first,
        std::size_t const true_count, OutIter1& dest_true, OutIter2& dest_false,
        Bits&& bits)
    {
        constexpr std::size_t size = partition_copy_block_size;
        if (true_count == size)
        {
            dest_true = util::copy(first, first + size, dest_true).out;
        }
        else if (true_count == 0)
        {
            dest_false = util::copy(first, first + size, dest_false).out;
        }
        else if (true_count >= size - max_rare)
        {
            partition_copy_runs(first, ~bits(), dest_true, dest_false);
        }
        else if (true_count <= max_rare)
        {
            partition_copy_runs(first, bits(), dest_false, dest_true);
        }
        else
        {
            return false;
        }
        return true;
    }

    // Copies the count elements starting at first, element i to dest_true if
    // is_true(i, first[i]), else to dest_false. is_true is called once for each
    // element, in order.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename OutIter1,
        typename OutIter2, typename F>
    constexpr std::pair<OutIter1, OutIter2> partition_copy_n(Iter first,
        std::size_t const count, OutIter1 dest_true, OutIter2 dest_false,
        F&& is_true)
    {
        std::size_t done = 0;
        if constexpr (partition_copy_in_blocks<Iter, OutIter1, OutIter2>())
        {
            if (!std::is_constant_evaluated())
            {
                constexpr std::size_t size = partition_copy_block_size;
                for (/**/; count - done >= size; done += size)
                {
                    // (compilers vectorize this loop for simple predicates)
                    std::array<bool, size> results;
                    std::size_t true_count = 0;
                    Iter const block = first + done;
                    for (std::size_t i = 0; i != size; ++i)
                    {
                        bool const result = is_true(done + i, block[i]);
                        results[i] = result;
                        true_count += result;
                    }
                    if (!partition_copy_even_block<4>(block, true_count,
                            dest_true, dest_false, [&results]() {
                                return partition_copy_result_bits(results);
                            }))
                    {
                        partition_copy_block(block, size, dest_true, dest_false,
                            [&results](std::size_t const i, auto const&) {
                                return results[i];
                            });
                    }
                }

                // (a few elements aren't worth the buffers)
                if (count - done >= 8)
                {
                    partition_copy_block(first + done, count - done, dest_true,
                        dest_false,
                        [&is_true, done](std::size_t const i, auto&& value) {
                            return static_cast<bool>(is_true(done + i, value));
                        });
                    done = count;
                }
                first += done;
            }
        }

        for (/**/; done != count; ++done, ++first)
        {
            if (is_true(done, *first))
            {
                *dest_true++ = *first;
            }
            else
            {
                *dest_false++ = *first;
            }
        }
        return {HPX_MOVE(dest_true), HPX_MOVE(dest_false)};
    }

    // The sequential dispatch point of partition_copy, a template on the kind
    // of the policy only (see policy_kind_t). The first form copies the
    // elements of a range the predicate holds for to dest_true and the others
    // to dest_false. The others are step 1 of the parallel partition_copy:
    // they count the elements of a part the predicate holds for, the third
    // form also stores its results.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_partition_copy_t final
      : hpx::detail::tag_dispatch<sequential_partition_copy_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename OutIter1, typename OutIter2,
            typename Pred, typename Proj>
        static constexpr hpx::tuple<InIter, OutIter1, OutIter2> invoke_default(
            InIter first, InIter last, OutIter1 dest_true, OutIter2 dest_false,
            Pred&& pred, Proj&& proj)
        {
            if constexpr (partition_copy_in_blocks<InIter, OutIter1,
                              OutIter2>())
            {
                auto result = partition_copy_n(first,
                    static_cast<std::size_t>(last - first), HPX_MOVE(dest_true),
                    HPX_MOVE(dest_false),
                    [&](std::size_t, auto&& value) -> bool {
                        return static_cast<bool>(
                            HPX_INVOKE(pred, HPX_INVOKE(proj, value)));
                    });
                return hpx::make_tuple(HPX_MOVE(last), HPX_MOVE(result.first),
                    HPX_MOVE(result.second));
            }
            else
            {
                while (first != last)
                {
                    if (HPX_INVOKE(pred, HPX_INVOKE(proj, *first)))
                    {
                        *dest_true++ = *first;
                    }
                    else
                    {
                        *dest_false++ = *first;
                    }
                    ++first;
                }
                return hpx::make_tuple(
                    HPX_MOVE(last), HPX_MOVE(dest_true), HPX_MOVE(dest_false));
            }
        }

        template <typename FwdIter, typename Pred, typename Proj>
        static constexpr std::size_t invoke_default(
            FwdIter part_begin, std::size_t part_size, Pred& pred, Proj& proj)
        {
            return static_cast<std::size_t>(
                sequential_count<ExPolicy>(part_begin, part_size, pred, proj));
        }

        template <typename FwdIter, typename Pred, typename Proj>
        static constexpr std::size_t invoke_default(FwdIter part_begin,
            std::size_t part_size, bool* results, Pred& pred, Proj& proj)
        {
            std::size_t true_count = 0;
            for (std::size_t i = 0; i != part_size; ++i, ++part_begin)
            {
                bool const result = static_cast<bool>(
                    HPX_INVOKE(pred, HPX_INVOKE(proj, *part_begin)));
                results[i] = result;
                true_count += result;
            }
            return true_count;
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_partition_copy_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::partition_copy;
    };

    // The parts are counted with sequential_count.
    template <typename Kind, typename Iter, typename Pred, typename Proj>
    struct parts_call_with_packs<sequential_partition_copy_t<Kind>, Iter, Pred,
        Proj>
      : parts_call_with_packs<sequential_count_t<Kind>, Iter, Pred, Proj>
    {
    };

// The kind keeps the unsequenced policies apart: sequential_count has
// unsequenced loops.
#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_partition_copy_t<policy_kind_t<ExPolicy>>
        sequential_partition_copy =
            sequential_partition_copy_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto sequential_partition_copy(
        Args&&... args)
    {
        return sequential_partition_copy_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Args, args)...);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // Whether the parallel partition_copy may call the predicate twice for
    // each element (T is the type the predicate is called with, the projected
    // element type): step 1 counts the elements it holds for, step 3
    // calls it again as it copies them. That needs no flags. It is done only
    // for predicates whose result doesn't depend on how often they are called:
    // the ones marked with hpx::simd_safe, which promises that, and
    // comparisons of builtin elements with a value; and for projections
    // without side effects (identities and data members). Any other predicate
    // is called once for each element, and step 1 stores its results.
    HPX_CXX_CORE_EXPORT template <typename Pred, typename Proj, typename T>
    inline constexpr bool partition_copy_calls_twice_v =
        (hpx::traits::is_simd_safe_v<Pred, T> ||
            (std::is_arithmetic_v<T> &&
                hpx::traits::is_memory_bound_builtin_operation<
                    std::decay_t<Pred>>::value)) &&
        (hpx::traits::is_identity_projection_v<Proj> ||
            std::is_member_object_pointer_v<std::decay_t<Proj>>);
}    // namespace hpx::parallel::detail
