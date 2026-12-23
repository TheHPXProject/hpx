//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/adjacent_difference.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>

#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_adjacent_difference
    {
        // Whether the kernel loads the packs of the elements and of the
        // elements before them from the contiguous ranges directly, calls op
        // with them and stores the result (instead of running the zipped
        // datapar loop): both ranges contiguous, of the same value type that
        // the backend puts into packs, and op called with packs.
        template <typename InIter, typename OutIter, typename Op>
        static constexpr bool has_contiguous_difference_kernel() noexcept
        {
            if constexpr (hpx::traits::is_contiguous_iterator_v<InIter> &&
                hpx::traits::is_contiguous_iterator_v<OutIter>)
            {
                using value_type = std::iter_value_t<InIter>;
                if constexpr (!std::is_volatile_v<std::remove_reference_t<
                                  std::iter_reference_t<InIter>>> &&
                    !std::is_volatile_v<std::remove_reference_t<
                        std::iter_reference_t<OutIter>>> &&
                    std::is_same_v<value_type, std::iter_value_t<OutIter>> &&
                    is_vectorizable_value_type_v<value_type>)
                {
                    using vector_type = traits::vector_pack_type_t<value_type,
                        hpx::execution::policy_traits<
                            std::decay_t<ExPolicy>>::num_lanes>;
                    if constexpr (traits::is_vector_pack_v<vector_type> &&
                        traits::vector_pack_size_v<vector_type> > 1)
                    {
                        return std::is_convertible_v<
                            std::invoke_result_t<Op&, vector_type, vector_type>,
                            vector_type>;
                    }
                }
            }
            return false;
        }

        // dest[i] = op(prev[i + 1], prev[i]) for the count elements after
        // prev
        template <typename T, typename Op>
        static void subtract_after(
            T const* prev, std::size_t count, T* dest, Op& op)
        {
            using vector_type = traits::vector_pack_type_t<T,
                hpx::execution::policy_traits<
                    std::decay_t<ExPolicy>>::num_lanes>;
            constexpr std::size_t num_lanes =
                traits::vector_pack_size_v<vector_type>;

            std::size_t i = 0;
            for (/**/; i + num_lanes <= count; i += num_lanes)
            {
                T const* v_prev = prev + i;
                T const* v_curr = prev + i + 1;
                T* out = dest + i;
                vector_type result = HPX_INVOKE(op,
                    traits::vector_pack_load<vector_type, T>::unaligned(v_curr),
                    traits::vector_pack_load<vector_type, T>::unaligned(
                        v_prev));
                traits::vector_pack_store<vector_type, T>::unaligned(
                    result, out);
            }
            for (/**/; i != count; ++i)
            {
                dest[i] = static_cast<T>(HPX_INVOKE(op, prev[i + 1], prev[i]));
            }
        }

        template <typename InIter, typename OutIter, typename Op>
        static constexpr OutIter call(
            InIter first, InIter last, OutIter dest, Op&& op)
        {
            if (first == last)
            {
                return dest;
            }

            auto count = hpx::parallel::detail::distance(first, last) - 1;

            InIter prev = first;
            *dest++ = *first++;

            if (count == 0)
            {
                return dest;
            }

            if constexpr (has_contiguous_difference_kernel<InIter, OutIter,
                              Op>())
            {
                subtract_after(std::to_address(prev),
                    static_cast<std::size_t>(count), std::to_address(dest), op);
                std::advance(dest, count);
                return dest;
            }

            using hpx::get;

            util::loop_n<std::decay_t<ExPolicy>>(
                hpx::util::zip_iterator(first, prev, dest), count,
                [op](auto&& it) mutable {
                    get<2>(*it) = HPX_INVOKE(op, get<0>(*it), get<1>(*it));
                });

            std::advance(dest, count);
            return dest;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Whether adjacent_difference called with ExPolicy, one of the policies
    // other than the vectorpack ones, from a range of InIter to a range of
    // OutIter runs the datapar kernel with datapar_kernel_policy_t<ExPolicy>,
    // subtracting with hpx::parallel::detail::minus instead of calling the
    // operation. This is the case where the backend has fast pack operations
    // (datapar_policy_takes_kernel_v), for contiguous ranges of the same
    // value type that the backend puts into packs (datapar_kernel_value_type_v)
    // and that aren't volatile, and an operation known to subtract (see
    // datapar_minus_v). Each lane gives the same value as the element-wise
    // subtraction: floating point subtraction rounds each lane as it rounds
    // a single value, and the integral lanes wrap around modulo 2^N as the
    // conversion of the (promoted) difference to the element type does. The
    // ranges must not overlap: the kernel reads the element before a pack
    // after storing the previous pack (see datapar_adjacent_difference_overlaps).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename Op>
    constexpr bool datapar_adjacent_difference_applies() noexcept
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<InIter> &&
            hpx::traits::is_contiguous_iterator_v<OutIter>)
        {
            using value_type = std::iter_value_t<InIter>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<InIter>>> &&
                !std::is_volatile_v<
                    std::remove_reference_t<std::iter_reference_t<OutIter>>> &&
                std::is_same_v<value_type, std::iter_value_t<OutIter>> &&
                datapar_kernel_value_type_v<value_type> &&
                datapar_minus_v<Op, value_type>)
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<
                                  traits::vector_pack_type_t<value_type, 0>>)
                {
                    return util::detail::iterator_datapar_compatible_v<
                        hpx::util::zip_iterator<InIter, InIter, OutIter>>;
                }
            }
        }
        return false;
    }

    // Whether the vectorpack policies keep the element-wise loop for a range
    // of InIter to a range of OutIter because the packs would compute
    // another value: the element-wise loop calls the operation with the
    // elements, which C++ promotes to int where they are of an integral type
    // narrower than int, and converts the result to the output's type; the
    // packs hold the elements' type and wrap around at its width. The two
    // agree where the output has the elements' type (the conversion wraps
    // around the same way), but not for a wider output (0 - 1 on unsigned
    // char gives -1 in an int, the packs 255).
    template <typename InIter, typename OutIter>
    inline constexpr bool datapar_adjacent_difference_promotes_v =
        std::is_integral_v<std::iter_value_t<InIter>> &&
        sizeof(std::iter_value_t<InIter>) < sizeof(int) &&
        !std::is_same_v<std::iter_value_t<InIter>, std::iter_value_t<OutIter>>;

    // Whether the destination of adjacent_difference overlaps the source
    // [first, last), which adjacent_difference allows for dest == first. The
    // kernel would then read elements it has already overwritten, the
    // element-wise loop keeps the element it reads instead.
    template <typename InIter, typename OutIter>
    bool datapar_adjacent_difference_overlaps(
        InIter first, InIter last, OutIter dest)
    {
        if (first == last)
        {
            return false;
        }

        if constexpr (hpx::traits::is_contiguous_iterator_v<InIter> &&
            hpx::traits::is_contiguous_iterator_v<OutIter>)
        {
            auto const count = static_cast<std::size_t>(last - first);
            auto const* src_begin =
                reinterpret_cast<unsigned char const volatile*>(
                    std::addressof(*first));
            auto const* src_end =
                src_begin + count * sizeof(std::iter_value_t<InIter>);
            auto const* dest_begin =
                reinterpret_cast<unsigned char const volatile*>(
                    std::addressof(*dest));
            auto const* dest_end =
                dest_begin + count * sizeof(std::iter_value_t<OutIter>);

            std::less<> const less;
            return less(dest_begin, src_end) && less(src_begin, dest_end);
        }
        else if constexpr (std::is_lvalue_reference_v<
                               std::iter_reference_t<InIter>> &&
            std::is_lvalue_reference_v<std::iter_reference_t<OutIter>> &&
            std::is_same_v<std::remove_cvref_t<std::iter_reference_t<InIter>>,
                std::iter_value_t<InIter>> &&
            std::is_same_v<std::remove_cvref_t<std::iter_reference_t<OutIter>>,
                std::iter_value_t<OutIter>>)
        {
            // Comparing iterators from different containers is not valid.
            return static_cast<void const volatile*>(std::addressof(*first)) ==
                static_cast<void const volatile*>(std::addressof(*dest));
        }
        else
        {
            // Without element addresses we cannot rule out an in-place call.
            return true;
        }
    }

    // The operation the kernel calls with packs of T: an operation known to
    // subtract values of T (datapar_minus_v) is replaced by
    // hpx::parallel::detail::minus, which subtracts packs (std::minus<T>
    // takes only values of T), other operations are called as they are.
    template <typename T, typename Op>
    constexpr decltype(auto) datapar_adjacent_difference_op(Op&& op) noexcept
    {
        if constexpr (datapar_minus_v<Op, T>)
        {
            return hpx::parallel::detail::minus{};
        }
        else
        {
            return HPX_FORWARD(Op, op);
        }
    }

    // The vectorpack policies take the kernel where the iterator allows it,
    // the others where datapar_adjacent_difference_applies accepts the call,
    // with datapar_kernel_policy_t<ExPolicy>. Both subtract with
    // hpx::parallel::detail::minus where the operation is known to subtract
    // (see datapar_adjacent_difference_op), and both keep the element-wise
    // loop for overlapping ranges and, the vectorpack policies, for elements
    // whose values the operation promotes (see
    // datapar_adjacent_difference_promotes_v).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename OutIter, typename Op>
        requires((hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
                     hpx::parallel::util::detail::iterator_datapar_compatible_v<
                         InIter>) ||
            datapar_adjacent_difference_applies<ExPolicy, InIter, OutIter,
                Op>())
    constexpr OutIter hpx_invoke(sequential_adjacent_difference_t<ExPolicy>,
        InIter first, Sent last, OutIter dest, Op&& op)
    {
        InIter const end = std::ranges::next(first, last);
        if constexpr (datapar_adjacent_difference_promotes_v<InIter, OutIter>)
        {
            return sequential_adjacent_difference_t<ExPolicy>::invoke_default(
                first, end, dest, HPX_FORWARD(Op, op));
        }
        else if (datapar_adjacent_difference_overlaps(first, end, dest))
        {
            return sequential_adjacent_difference_t<ExPolicy>::invoke_default(
                first, end, dest, HPX_FORWARD(Op, op));
        }

        if constexpr (hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_adjacent_difference<ExPolicy>::call(first, end, dest,
                datapar_adjacent_difference_op<std::iter_value_t<InIter>>(
                    HPX_FORWARD(Op, op)));
        }
        else
        {
            return datapar_adjacent_difference<
                datapar_kernel_policy_t<ExPolicy>>::call(first, end, dest,
                hpx::parallel::detail::minus{});
        }
    }

    // A part of the parallel adjacent_difference (see
    // sequential_adjacent_difference_t), as above: the vectorpack policies
    // run it with their datapar loops, the others where
    // datapar_adjacent_difference_applies accepts the call, both with the
    // element-wise loop for elements whose values the operation promotes
    // (see datapar_adjacent_difference_promotes_v). The parallel
    // adjacent_difference doesn't allow overlapping ranges.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename Op>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_adjacent_difference_applies<ExPolicy, InIter, OutIter,
                Op>())
    void hpx_invoke(sequential_adjacent_difference_t<ExPolicy>,
        hpx::util::zip_iterator<InIter, InIter, OutIter> part_begin,
        std::size_t part_size, Op&& op)
    {
        if constexpr (datapar_adjacent_difference_promotes_v<InIter, OutIter>)
        {
            util::loop_n<hpx::execution::sequenced_policy>(
                part_begin, part_size, [&op](auto&& it) {
                    using hpx::get;
                    get<2>(*it) = HPX_INVOKE(op, get<0>(*it), get<1>(*it));
                });
            return;
        }

        using kernel_type =
            datapar_adjacent_difference<datapar_kernel_policy_t<ExPolicy>>;
        auto mapped_op =
            datapar_adjacent_difference_op<std::iter_value_t<InIter>>(
                HPX_FORWARD(Op, op));

        if constexpr (kernel_type::template has_contiguous_difference_kernel<
                          InIter, OutIter, decltype(mapped_op)>())
        {
            // (the part's first element and the one before it)
            auto const& iters = part_begin.get_iterator_tuple();
            if (part_size != 0)
            {
                kernel_type::subtract_after(std::to_address(hpx::get<1>(iters)),
                    part_size, std::to_address(hpx::get<2>(iters)), mapped_op);
            }
        }
        else
        {
            util::loop_n<datapar_kernel_policy_t<ExPolicy>>(
                part_begin, part_size, [&mapped_op](auto&& it) {
                    using hpx::get;
                    get<2>(*it) =
                        HPX_INVOKE(mapped_op, get<0>(*it), get<1>(*it));
                });
        }
    }
}    // namespace hpx::parallel::detail

#endif
