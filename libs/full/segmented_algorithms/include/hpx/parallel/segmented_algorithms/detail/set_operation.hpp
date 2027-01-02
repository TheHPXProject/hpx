//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/assert.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <functional>
#include <iterator>
#include <numeric>
#include <stdexcept>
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

        explicit segmented_set_input_stream(
            std::vector<partition_range<local_iterator>> ranges)
          : ranges_(HPX_MOVE(ranges))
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

        typename std::vector<value_type>::const_reference front() const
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

    template <segmented_set_kind Kind, typename Input1, typename Input2,
        typename Comp, typename Proj1, typename Proj2, typename Emit>
    void merge_segmented_set_inputs(Input1& input1, Input2& input2, Comp& comp,
        Proj1& proj1, Proj2& proj2, Emit&& emit)
    {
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
                    emit(input1.front());
                input1.pop();
                ready1 = input1.has_value();
            }
            else if (std::invoke(comp, std::invoke(proj2, input2.front()),
                         std::invoke(proj1, input1.front())))
            {
                if constexpr (Kind == segmented_set_kind::unite ||
                    Kind == segmented_set_kind::symmetric_subtract)
                    emit(input2.front());
                input2.pop();
                ready2 = input2.has_value();
            }
            else
            {
                if constexpr (Kind == segmented_set_kind::unite ||
                    Kind == segmented_set_kind::intersect)
                    emit(input1.front());
                input1.pop();
                input2.pop();
                ready1 = input1.has_value();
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
                emit(input1.front());
            input1.pop();
            ready1 = input1.has_value();
        }
        while (ready2 &&
            (Kind == segmented_set_kind::unite ||
                Kind == segmented_set_kind::symmetric_subtract))
        {
            if constexpr (Kind == segmented_set_kind::unite ||
                Kind == segmented_set_kind::symmetric_subtract)
                emit(input2.front());
            input2.pop();
            ready2 = input2.has_value();
        }
    }

    // Sample at most 64 values across all physical partitions. These samples
    // only choose work boundaries; no input data is gathered by the caller.
    template <typename ExPolicy, typename Iter>
    auto sample_segmented_set_keys(Iter first, Iter last)
    {
        using traits = hpx::traits::segmented_iterator_traits<Iter>;
        using local_iterator = typename traits::local_iterator;
        using value_type = typename std::iterator_traits<Iter>::value_type;

        std::vector<hpx::future<collected_partition_values<value_type>>>
            pending;
        auto const ranges = make_partition_ranges(first, last);
        constexpr std::size_t max_samples = 64;
        auto const total = static_cast<std::size_t>(last - first);
        auto const samples_per_range =
            (std::min) (ranges.size(), max_samples / std::size_t{4});
        auto const sample_count =
            (std::min) (total, std::size_t{4} * samples_per_range);
        if (sample_count == 0)
            return std::vector<value_type>{};

        auto const step = total / sample_count + (total % sample_count != 0);
        pending.reserve((std::min) (ranges.size(), sample_count));
        std::size_t range_offset = 0;
        std::size_t next_sample = 0;
        hpx::detail::try_catch_exception_ptr(
            [&] {
                for (auto const& range : ranges)
                {
                    auto const size = static_cast<std::size_t>(
                        std::distance(range.first, range.last));
                    std::vector<indexed_partition_range<local_iterator>>
                        samples;
                    while (next_sample < range_offset + size)
                    {
                        auto const offset = next_sample - range_offset;
                        auto at = std::next(
                            range.first, static_cast<std::ptrdiff_t>(offset));
                        samples.push_back({samples.size(),
                            {range.partition_id, at, std::next(at)}});
                        next_sample += step;
                    }
                    if (!samples.empty())
                        pending.push_back(
                            capture_async<value_type, local_iterator>(
                                range.partition_id, HPX_MOVE(samples)));
                    range_offset += size;
                }
            },
            [&](std::exception_ptr ep) {
                wait_for_started(pending);
                std::rethrow_exception(HPX_MOVE(ep));
            });

        auto captured = get_capture_results<ExPolicy>(HPX_MOVE(pending));
        std::vector<value_type> keys;
        keys.reserve(sample_count);
        for (auto& part : captured)
            keys.insert(keys.end(),
                std::make_move_iterator(part.values.begin()),
                std::make_move_iterator(part.values.end()));
        return keys;
    }

    template <typename Local, typename Key, typename Comp, typename Proj,
        typename KeyProj>
    struct segmented_set_lower_bound_worker
    {
        static std::vector<std::size_t> call(partition_range<Local> range,
            std::vector<Key> keys, Comp comp, Proj proj, KeyProj key_proj)
        {
            using traits = hpx::traits::segmented_local_iterator_traits<Local>;
            auto const first = traits::local(range.first);
            auto const last = traits::local(range.last);
            std::vector<std::size_t> positions;
            positions.reserve(keys.size());
            for (auto const& key : keys)
            {
                auto const found = std::lower_bound(
                    first, last, key, [&](auto const& value, Key const& bound) {
                        return std::invoke(comp, std::invoke(proj, value),
                            std::invoke(key_proj, bound));
                    });
                positions.push_back(
                    static_cast<std::size_t>(std::distance(first, found)));
            }
            return positions;
        }
    };

    HPX_CXX_EXPORT template <typename Local, typename Key, typename Comp,
        typename Proj, typename KeyProj>
    struct segmented_set_lower_bound_action
      : hpx::actions::make_action<std::vector<std::size_t> (*)(
                                      partition_range<Local>, std::vector<Key>,
                                      Comp, Proj, KeyProj),
            &segmented_set_lower_bound_worker<Local, Key, Comp, Proj,
                KeyProj>::call,
            segmented_set_lower_bound_action<Local, Key, Comp, Proj,
                KeyProj>>::type
    {
    };

    template <typename ExPolicy, typename Local, typename Key, typename Comp,
        typename Proj, typename KeyProj>
    std::vector<std::size_t> segmented_set_global_lower_bounds(
        std::vector<partition_range<Local>> const& ranges,
        std::vector<Key> const& keys, Comp const& comp, Proj const& proj,
        KeyProj const& key_proj)
    {
        using action =
            segmented_set_lower_bound_action<Local, Key, Comp, Proj, KeyProj>;
        std::vector<hpx::future<std::vector<std::size_t>>> pending;
        pending.reserve(ranges.size());
        hpx::detail::try_catch_exception_ptr(
            [&] {
                for (auto const& range : ranges)
                    pending.push_back(
                        hpx::async(action{}, hpx::colocated(range.partition_id),
                            range, keys, comp, proj, key_proj));
            },
            [&](std::exception_ptr ep) {
                wait_for_started(pending);
                std::rethrow_exception(HPX_MOVE(ep));
            });
        auto local = get_capture_results<ExPolicy>(HPX_MOVE(pending));
        std::vector<std::size_t> positions(keys.size(), 0);
        for (auto const& part : local)
            for (std::size_t i = 0; i != positions.size(); ++i)
                positions[i] += part[i];
        return positions;
    }

    template <typename ExPolicy, typename Iter1, typename Iter2, typename Comp,
        typename Proj1, typename Proj2>
    std::vector<std::pair<std::size_t, std::size_t>> make_segmented_set_cuts(
        Iter1 first1, Iter1 last1, Iter2 first2, Iter2 last2, Comp const& comp,
        Proj1 const& proj1, Proj2 const& proj2)
    {
        auto ranges1 = make_partition_ranges(first1, last1);
        auto ranges2 = make_partition_ranges(first2, last2);
        auto keys1 = sample_segmented_set_keys<ExPolicy>(first1, last1);
        auto keys2 = sample_segmented_set_keys<ExPolicy>(first2, last2);
        std::vector<std::pair<std::size_t, std::size_t>> cuts;
        cuts.emplace_back(0, 0);
        auto add_keys = [&](auto const& keys, auto const& key_proj) {
            auto offset1 = segmented_set_global_lower_bounds<ExPolicy>(
                ranges1, keys, comp, proj1, key_proj);
            auto offset2 = segmented_set_global_lower_bounds<ExPolicy>(
                ranges2, keys, comp, proj2, key_proj);
            for (std::size_t i = 0; i != keys.size(); ++i)
                cuts.emplace_back(offset1[i], offset2[i]);
        };
        if (!keys1.empty())
            add_keys(keys1, proj1);
        if (!keys2.empty())
            add_keys(keys2, proj2);
        cuts.emplace_back(static_cast<std::size_t>(last1 - first1),
            static_cast<std::size_t>(last2 - first2));
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        for (std::size_t i = 1; i != cuts.size(); ++i)
            HPX_ASSERT(cuts[i - 1].second <= cuts[i].second);
        return cuts;
    }

    // A worker keeps at most one parcel of output before sending it directly
    // to the partition that owns the corresponding destination range.
    template <typename Local, typename Value>
    class segmented_set_direct_output
    {
        std::vector<partition_range<Local>> ranges_;
        std::vector<Value> values_;
        std::size_t range_index_ = 0;

    public:
        explicit segmented_set_direct_output(
            std::vector<partition_range<Local>> ranges)
          : ranges_(HPX_MOVE(ranges))
        {
            values_.reserve((std::min) (segmented_set_block_elements,
                max_capture_batch_elements<Value, Value>()));
        }

        template <typename Input>
        void push(Input const& value)
        {
            values_.push_back(value);
            if (values_.size() == values_.capacity())
                flush();
        }

        void flush()
        {
            std::size_t offset = 0;
            while (offset != values_.size())
            {
                if (range_index_ == ranges_.size())
                    throw std::logic_error("segmented set output too small");
                auto& range = ranges_[range_index_];
                if (range.first == range.last)
                {
                    ++range_index_;
                    continue;
                }
                auto const count = (std::min) (values_.size() - offset,
                    static_cast<std::size_t>(
                        std::distance(range.first, range.last)));
                using difference_type =
                    typename std::vector<Value>::difference_type;
                std::vector<Value> block(
                    values_.begin() + static_cast<difference_type>(offset),
                    values_.begin() +
                        static_cast<difference_type>(offset + count));
                dispatch(range.partition_id, captured_copy<Local, Local>{},
                    hpx::execution::seq, std::true_type{}, HPX_MOVE(block),
                    range.first);
                std::advance(range.first, static_cast<std::ptrdiff_t>(count));
                if (range.first == range.last)
                    ++range_index_;
                offset += count;
            }
            values_.clear();
        }
    };

    template <typename Iter1, typename Iter2>
    struct segmented_set_piece
    {
        using local1 = typename hpx::traits::segmented_iterator_traits<
            Iter1>::local_iterator;
        using local2 = typename hpx::traits::segmented_iterator_traits<
            Iter2>::local_iterator;

        std::vector<partition_range<local1>> input1;
        std::vector<partition_range<local2>> input2;
        hpx::id_type locality;
    };

    template <typename Iter1, typename Iter2>
    hpx::id_type choose_segmented_set_locality(
        segmented_set_piece<Iter1, Iter2> const& piece)
    {
        std::vector<std::pair<hpx::id_type, std::size_t>> weights;
        auto add = [&weights](auto const& ranges, std::size_t item_size) {
            for (auto const& range : ranges)
            {
                auto const locality =
                    get_partition_locality(range.partition_id);
                auto const bytes = item_size *
                    static_cast<std::size_t>(
                        std::distance(range.first, range.last));
                auto it = std::find_if(weights.begin(), weights.end(),
                    [&](auto const& entry) { return entry.first == locality; });
                if (it == weights.end())
                    weights.emplace_back(locality, bytes);
                else
                    it->second += bytes;
            }
        };
        add(piece.input1,
            sizeof(typename std::iterator_traits<Iter1>::value_type));
        add(piece.input2,
            sizeof(typename std::iterator_traits<Iter2>::value_type));
        HPX_ASSERT(!weights.empty());
        return std::max_element(weights.begin(), weights.end(),
            [](auto const& lhs, auto const& rhs) {
                return lhs.second < rhs.second;
            })
            ->first;
    }

    template <segmented_set_kind Kind, typename ExPolicy, typename Iter1,
        typename Iter2, typename Iter3, typename Comp, typename Proj1,
        typename Proj2>
    struct segmented_set_piece_worker
    {
        using local1 = typename hpx::traits::segmented_iterator_traits<
            Iter1>::local_iterator;
        using local2 = typename hpx::traits::segmented_iterator_traits<
            Iter2>::local_iterator;
        using local3 = typename hpx::traits::segmented_iterator_traits<
            Iter3>::local_iterator;
        using input1_type = std::vector<partition_range<local1>>;
        using input2_type = std::vector<partition_range<local2>>;
        using target_type = std::vector<partition_range<local3>>;
        using comp_type = Comp;
        using proj1_type = Proj1;
        using proj2_type = Proj2;

        static std::size_t count(input1_type ranges1, input2_type ranges2,
            Comp comp, Proj1 proj1, Proj2 proj2)
        {
            segmented_set_input_stream<ExPolicy, Iter1> input1(
                HPX_MOVE(ranges1));
            segmented_set_input_stream<ExPolicy, Iter2> input2(
                HPX_MOVE(ranges2));
            std::size_t result = 0;
            merge_segmented_set_inputs<Kind>(input1, input2, comp, proj1, proj2,
                [&](auto const&) { ++result; });
            return result;
        }

        static std::size_t write(input1_type ranges1, input2_type ranges2,
            target_type targets, Comp comp, Proj1 proj1, Proj2 proj2)
        {
            using value_type = typename std::iterator_traits<Iter3>::value_type;
            segmented_set_input_stream<ExPolicy, Iter1> input1(
                HPX_MOVE(ranges1));
            segmented_set_input_stream<ExPolicy, Iter2> input2(
                HPX_MOVE(ranges2));
            segmented_set_direct_output<local3, value_type> output(
                HPX_MOVE(targets));
            std::size_t result = 0;
            merge_segmented_set_inputs<Kind>(
                input1, input2, comp, proj1, proj2, [&](auto const& value) {
                    output.push(value);
                    ++result;
                });
            output.flush();
            return result;
        }
    };

    HPX_CXX_EXPORT template <typename Worker>
    struct segmented_set_count_action
      : hpx::actions::make_action<
            std::size_t (*)(typename Worker::input1_type,
                typename Worker::input2_type, typename Worker::comp_type,
                typename Worker::proj1_type, typename Worker::proj2_type),
            &Worker::count, segmented_set_count_action<Worker>>::type
    {
    };

    HPX_CXX_EXPORT template <typename Worker>
    struct segmented_set_write_action
      : hpx::actions::make_action<
            std::size_t (*)(typename Worker::input1_type,
                typename Worker::input2_type, typename Worker::target_type,
                typename Worker::comp_type, typename Worker::proj1_type,
                typename Worker::proj2_type),
            &Worker::write, segmented_set_write_action<Worker>>::type
    {
    };

    HPX_CXX_EXPORT template <segmented_set_kind Kind, typename ExPolicy,
        typename Iter1, typename Iter2, typename Iter3, typename Comp,
        typename Proj1, typename Proj2>
    util::in_in_out_result<Iter1, Iter2, Iter3> run_segmented_set_operation(
        Iter1 first1, Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest,
        Comp& comp, Proj1& proj1, Proj2& proj2);

    template <segmented_set_kind Kind, typename ExPolicy, typename Iter1,
        typename Iter2, typename Iter3, typename Comp, typename Proj1,
        typename Proj2>
    util::in_in_out_result<Iter1, Iter2, Iter3>
    run_distributed_segmented_set_operation(Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp& comp, Proj1& proj1,
        Proj2& proj2)
    {
        using worker = segmented_set_piece_worker<Kind, ExPolicy, Iter1, Iter2,
            Iter3, Comp, Proj1, Proj2>;
        using count_action = segmented_set_count_action<worker>;
        using write_action = segmented_set_write_action<worker>;
        constexpr std::size_t window = 8;

        if constexpr (Kind == segmented_set_kind::intersect)
        {
            if (first1 == last1 || first2 == last2)
                return {last1, last2, dest};
        }

        // Small ranges do not amortize splitter discovery and two passes.
        // Divide before multiplying so this byte heuristic cannot overflow.
        constexpr std::size_t small_input_bytes = 1024 * 1024;
        auto const size1 = static_cast<std::size_t>(last1 - first1);
        auto const size2 = static_cast<std::size_t>(last2 - first2);
        using value1 = typename std::iterator_traits<Iter1>::value_type;
        using value2 = typename std::iterator_traits<Iter2>::value_type;
        if (size1 <= small_input_bytes / sizeof(value1) &&
            size2 <=
                (small_input_bytes - size1 * sizeof(value1)) / sizeof(value2))
            return run_segmented_set_operation<Kind, ExPolicy>(
                first1, last1, first2, last2, dest, comp, proj1, proj2);

        // With one locality there is no remote comparison traffic to avoid.
        // The initial count is locally available; a live count queries AGAS.
        if (hpx::get_initial_num_localities() == 1)
            return run_segmented_set_operation<Kind, ExPolicy>(
                first1, last1, first2, last2, dest, comp, proj1, proj2);

        auto const cuts = make_segmented_set_cuts<ExPolicy>(
            first1, last1, first2, last2, comp, proj1, proj2);
        std::vector<segmented_set_piece<Iter1, Iter2>> pieces;
        pieces.reserve(cuts.size() - 1);
        for (std::size_t i = 1; i != cuts.size(); ++i)
        {
            auto const& previous = cuts[i - 1];
            auto const& next = cuts[i];
            if (previous == next)
                continue;
            if constexpr (Kind == segmented_set_kind::intersect)
            {
                if (previous.first == next.first ||
                    previous.second == next.second)
                    continue;
            }
            auto range1 = make_partition_ranges(
                first1 + static_cast<std::ptrdiff_t>(previous.first),
                first1 + static_cast<std::ptrdiff_t>(next.first));
            auto range2 = make_partition_ranges(
                first2 + static_cast<std::ptrdiff_t>(previous.second),
                first2 + static_cast<std::ptrdiff_t>(next.second));
            segmented_set_piece<Iter1, Iter2> piece{
                HPX_MOVE(range1), HPX_MOVE(range2), hpx::invalid_id};
            piece.locality = choose_segmented_set_locality(piece);
            pieces.push_back(HPX_MOVE(piece));
        }

        if (pieces.empty())
            return {last1, last2, dest};

        // An unsplittable key interval has no parallel comparison work. The
        // bounded coordinator merge reads it once instead of counting and
        // rereading it on an input locality.
        if (pieces.size() == 1)
            return run_segmented_set_operation<Kind, ExPolicy>(
                first1, last1, first2, last2, dest, comp, proj1, proj2);

        std::vector<std::size_t> counts;
        counts.reserve(pieces.size());
        std::vector<hpx::future<std::size_t>> pending;
        pending.reserve(window);
        auto finish_counts = [&]() {
            auto ready = get_capture_results<ExPolicy>(HPX_MOVE(pending));
            counts.insert(counts.end(), ready.begin(), ready.end());
            pending.clear();
            pending.reserve(window);
        };
        hpx::detail::try_catch_exception_ptr(
            [&] {
                for (auto const& piece : pieces)
                {
                    pending.push_back(hpx::async(count_action{}, piece.locality,
                        piece.input1, piece.input2, comp, proj1, proj2));
                    if (pending.size() == window)
                        finish_counts();
                }
                if (!pending.empty())
                    finish_counts();
            },
            [&](std::exception_ptr ep) {
                wait_for_started(pending);
                std::rethrow_exception(HPX_MOVE(ep));
            });

        pending.clear();
        std::size_t total = 0;
        std::vector<std::size_t> expected_write_counts;
        expected_write_counts.reserve(window);
        auto finish_writes = [&]() {
            auto written = get_capture_results<ExPolicy>(HPX_MOVE(pending));
            if (written != expected_write_counts)
                throw std::logic_error(
                    "segmented set inputs changed between passes");
            pending.clear();
            pending.reserve(window);
            expected_write_counts.clear();
        };
        hpx::detail::try_catch_exception_ptr(
            [&] {
                for (std::size_t i = 0; i != pieces.size(); ++i)
                {
                    if (counts[i] == 0)
                        continue;
                    auto targets = make_partition_ranges(
                        dest + static_cast<std::ptrdiff_t>(total),
                        dest + static_cast<std::ptrdiff_t>(total + counts[i]));
                    total += counts[i];
                    pending.push_back(hpx::async(write_action{},
                        pieces[i].locality, pieces[i].input1, pieces[i].input2,
                        HPX_MOVE(targets), comp, proj1, proj2));
                    expected_write_counts.push_back(counts[i]);
                    if constexpr (std::is_same_v<typename std::iterator_traits<
                                                     Iter3>::value_type,
                                      bool>)
                    {
                        finish_writes();
                    }
                    else if (pending.size() == window)
                    {
                        finish_writes();
                    }
                }
                if (!pending.empty())
                    finish_writes();
            },
            [&](std::exception_ptr ep) {
                wait_for_started(pending);
                std::rethrow_exception(HPX_MOVE(ep));
            });
        return {last1, last2, dest + static_cast<std::ptrdiff_t>(total)};
    }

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
        merge_segmented_set_inputs<Kind>(input1, input2, comp, proj1, proj2,
            [&](auto const& value) { output.push(value); });
        return {last1, last2, output.finish()};
    }

    HPX_CXX_EXPORT template <segmented_set_kind Kind, typename ExPolicy,
        typename Iter1, typename Iter2, typename Iter3, typename Comp,
        typename Proj1, typename Proj2>
    util::detail::algorithm_result_t<ExPolicy,
        util::in_in_out_result<Iter1, Iter2, Iter3>>
    segmented_set_operation(ExPolicy policy, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp, Proj1 proj1,
        Proj2 proj2)
    {
        using policy_type = std::decay_t<ExPolicy>;
        using result_type = util::in_in_out_result<Iter1, Iter2, Iter3>;
        using parameters_type = typename policy_type::executor_parameters_type;
        using executor_type = typename policy_type::executor_type;

        auto run = [policy, first1, last1, first2, last2, dest,
                       comp = HPX_MOVE(comp), proj1 = HPX_MOVE(proj1),
                       proj2 = HPX_MOVE(proj2)]() mutable -> result_type {
            try
            {
                hpx::parallel::util::detail::scoped_executor_parameters_ref<
                    parameters_type, executor_type>
                    scoped_params(policy.parameters(), policy.executor());

                auto result = [&]() -> result_type {
                    if constexpr (hpx::is_sequenced_execution_policy_v<
                                      policy_type> ||
                        !std::is_empty_v<Comp> ||
                        !std::is_trivially_copyable_v<Comp> ||
                        !std::is_empty_v<Proj1> ||
                        !std::is_trivially_copyable_v<Proj1> ||
                        !std::is_empty_v<Proj2> ||
                        !std::is_trivially_copyable_v<Proj2>)
                    {
                        return run_segmented_set_operation<Kind, policy_type>(
                            first1, last1, first2, last2, dest, comp, proj1,
                            proj2);
                    }
                    else
                    {
                        return run_distributed_segmented_set_operation<Kind,
                            policy_type>(first1, last1, first2, last2, dest,
                            comp, proj1, proj2);
                    }
                }();
                scoped_params.mark_end_of_scheduling();
                return result;
            }
            catch (...)
            {
                hpx::parallel::util::detail::handle_local_exceptions<
                    policy_type>::call(std::current_exception());
                std::terminate();
            }
        };

        if constexpr (hpx::is_async_execution_policy_v<policy_type>)
            return hpx::parallel::execution::async_execute(
                policy.executor(), HPX_MOVE(run));
        else
            return hpx::parallel::execution::sync_execute(
                policy.executor(), HPX_MOVE(run));
    }
}    // namespace hpx::parallel::detail
