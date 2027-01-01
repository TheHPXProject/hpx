//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    // Keep each parcel and the coordinator's buffers bounded independently of
    // the number of elements in the distributed input ranges.
    inline constexpr std::size_t segmented_set_block_elements = 16384;

    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter>
    class segmented_set_input_stream
    {
        using traits = hpx::traits::segmented_iterator_traits<Iter>;
        using local_iterator = typename traits::local_iterator;

        std::vector<partition_range<local_iterator>> ranges_;
        std::size_t range_index_ = 0;
        std::vector<typename std::iterator_traits<Iter>::value_type> values_;
        std::size_t value_index_ = 0;

    public:
        using value_type = typename std::iterator_traits<Iter>::value_type;

        segmented_set_input_stream(Iter first, Iter last)
          : ranges_(make_partition_ranges(first, last))
        {
        }

        bool has_value()
        {
            while (value_index_ == values_.size())
            {
                if (range_index_ == ranges_.size())
                    return false;

                auto& range = ranges_[range_index_];
                std::size_t const count = (std::min) (static_cast<std::size_t>(
                                                          std::distance(
                                                              range.first,
                                                              range.last)),
                    (std::min) (segmented_set_block_elements,
                        max_capture_batch_elements<value_type, value_type>()));

                auto next = std::next(range.first,
                    static_cast<typename std::iterator_traits<
                        local_iterator>::difference_type>(count));
                std::vector<indexed_partition_range<local_iterator>> request{
                    {0, {range.partition_id, range.first, next}}};
                auto captured = get_capture_result<ExPolicy>(
                    capture_async<value_type, local_iterator>(
                        range.partition_id, HPX_MOVE(request)));
                values_ = HPX_MOVE(captured.values);
                value_index_ = 0;
                range.first = HPX_MOVE(next);
                if (range.first == range.last)
                    ++range_index_;
            }
            return true;
        }

        value_type const& front() const
        {
            return values_[value_index_];
        }

        void pop() noexcept
        {
            ++value_index_;
        }
    };

    HPX_CXX_EXPORT template <typename Iter3>
    class segmented_set_output_stream
    {
        using traits = hpx::traits::segmented_iterator_traits<Iter3>;
        using local_iterator = typename traits::local_iterator;
        using value_type = typename std::iterator_traits<Iter3>::value_type;

        Iter3 dest_;
        std::vector<value_type> values_;

    public:
        explicit segmented_set_output_stream(Iter3 dest)
          : dest_(HPX_MOVE(dest))
        {
            values_.reserve((std::min) (segmented_set_block_elements,
                max_capture_batch_elements<value_type, value_type>()));
        }

        template <typename Value>
        void push(Value const& value)
        {
            values_.push_back(value);
            if (values_.size() == values_.capacity())
                flush();
        }

        void flush()
        {
            if (values_.empty())
                return;

            auto next = std::next(dest_,
                static_cast<
                    typename std::iterator_traits<Iter3>::difference_type>(
                    values_.size()));
            auto ranges = make_partition_ranges(dest_, next);
            std::size_t offset = 0;
            for (auto const& range : ranges)
            {
                std::size_t const count = static_cast<std::size_t>(
                    std::distance(range.first, range.last));
                using difference_type =
                    typename std::vector<value_type>::difference_type;
                std::vector<value_type> block(
                    values_.begin() + static_cast<difference_type>(offset),
                    values_.begin() +
                        static_cast<difference_type>(offset + count));
                dispatch(range.partition_id,
                    captured_copy<local_iterator, local_iterator>{},
                    hpx::execution::seq, std::true_type{}, HPX_MOVE(block),
                    range.first);
                offset += count;
            }
            dest_ = HPX_MOVE(next);
            values_.clear();
        }

        Iter3 finish()
        {
            flush();
            return dest_;
        }
    };

    HPX_CXX_EXPORT enum class segmented_set_kind {
        unite,
        intersect,
        subtract,
        symmetric_subtract
    };

    HPX_CXX_EXPORT template <segmented_set_kind Kind, typename ExPolicy,
        typename Iter1, typename Iter2, typename Iter3, typename Comp,
        typename Proj1, typename Proj2>
    util::in_in_out_result<Iter1, Iter2, Iter3> run_segmented_set_operation(
        Iter1 first1, Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest,
        Comp& comp, Proj1& proj1, Proj2& proj2)
    {
        segmented_set_input_stream<ExPolicy, Iter1> input1(first1, last1);
        segmented_set_input_stream<ExPolicy, Iter2> input2(first2, last2);
        segmented_set_output_stream<Iter3> output(HPX_MOVE(dest));

        bool ready1 = input1.has_value();
        bool ready2;
        if constexpr (Kind == segmented_set_kind::intersect ||
            Kind == segmented_set_kind::subtract)
            ready2 = ready1 && input2.has_value();
        else
            ready2 = input2.has_value();
        while (ready1 && ready2)
        {
            if (std::invoke(comp, std::invoke(proj1, input1.front()),
                    std::invoke(proj2, input2.front())))
            {
                if constexpr (Kind != segmented_set_kind::intersect)
                    output.push(input1.front());
                input1.pop();
                ready1 = input1.has_value();
            }
            else if (std::invoke(comp, std::invoke(proj2, input2.front()),
                         std::invoke(proj1, input1.front())))
            {
                if constexpr (Kind == segmented_set_kind::unite ||
                    Kind == segmented_set_kind::symmetric_subtract)
                    output.push(input2.front());
                input2.pop();
                ready2 = input2.has_value();
            }
            else
            {
                // For equivalent values, the first range precedes the second.
                if constexpr (Kind == segmented_set_kind::unite ||
                    Kind == segmented_set_kind::intersect)
                    output.push(input1.front());
                input1.pop();
                input2.pop();
                ready1 = input1.has_value();
                // Intersection and difference need no further B values if A
                // has ended; avoid another remote read in that case.
                if constexpr (Kind == segmented_set_kind::intersect ||
                    Kind == segmented_set_kind::subtract)
                    ready2 = ready1 && input2.has_value();
                else
                    ready2 = input2.has_value();
            }
        }
        while (ready1 && Kind != segmented_set_kind::intersect)
        {
            if constexpr (Kind != segmented_set_kind::intersect)
                output.push(input1.front());
            input1.pop();
            ready1 = input1.has_value();
        }
        while (ready2 &&
            (Kind == segmented_set_kind::unite ||
                Kind == segmented_set_kind::symmetric_subtract))
        {
            if constexpr (Kind == segmented_set_kind::unite ||
                Kind == segmented_set_kind::symmetric_subtract)
                output.push(input2.front());
            input2.pop();
            ready2 = input2.has_value();
        }
        return {last1, last2, output.finish()};
    }

    HPX_CXX_EXPORT template <segmented_set_kind Kind, typename ExPolicy,
        typename Iter1, typename Iter2, typename Iter3, typename Comp,
        typename Proj1, typename Proj2>
    util::detail::algorithm_result_t<ExPolicy,
        util::in_in_out_result<Iter1, Iter2, Iter3>>
    segmented_set_operation([[maybe_unused]] ExPolicy policy, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest, Comp comp,
        Proj1 proj1, Proj2 proj2)
    {
        using policy_type = std::decay_t<ExPolicy>;
        using result_type = util::in_in_out_result<Iter1, Iter2, Iter3>;

        auto run = [first1, last1, first2, last2, dest, comp = HPX_MOVE(comp),
                       proj1 = HPX_MOVE(proj1),
                       proj2 = HPX_MOVE(proj2)]() mutable -> result_type {
            try
            {
                return run_segmented_set_operation<Kind, policy_type>(
                    first1, last1, first2, last2, dest, comp, proj1, proj2);
            }
            catch (...)
            {
                hpx::parallel::util::detail::handle_local_exceptions<
                    policy_type>::call(std::current_exception());
                std::terminate();
            }
        };

        if constexpr (hpx::is_async_execution_policy_v<policy_type>)
            return hpx::async(HPX_MOVE(run));
        else
            return run();
    }
}    // namespace hpx::parallel::detail
