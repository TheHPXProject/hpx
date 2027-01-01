//  Copyright (c) 2026 Bharath Kollanur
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
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <limits>
#include <list>
#include <memory>
#include <numeric>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////

    HPX_CXX_EXPORT template <typename ExPolicy, typename T>
    HPX_FORCEINLINE T get_capture_result(hpx::future<T>&& ready)
    {
        using policy_type = std::decay_t<ExPolicy>;

        ready.wait();
        if (ready.has_exception())
        {
            std::exception_ptr const exception = ready.get_exception_ptr();

            std::list<std::exception_ptr> errors;

            parallel::util::detail::handle_remote_exceptions<policy_type>::call(
                exception, errors);

            if (errors.empty())
            {
                std::rethrow_exception(exception);
            }

            throw hpx::exception_list(HPX_MOVE(errors));
        }

        return ready.get();
    }

    // Waits for the futures of the work a segmented algorithm has started,
    // when starting more of it fails: destroying a future doesn't wait for its
    // action, and the caller may reuse the destination as soon as the
    // exception arrives. A slot reserved for work that didn't start holds no
    // shared state. Called through try_catch_exception_ptr, so that the wait
    // happens outside the handler.
    HPX_CXX_EXPORT template <typename Futures>
    void wait_for_started(Futures& started)
    {
        for (auto& operation : started)
        {
            if (operation.valid())
                operation.wait();
        }
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename T>
    HPX_FORCEINLINE hpx::future<T> handle_capture_exceptions(
        hpx::future<T>&& operation)
    {
        return HPX_MOVE(operation).then([](hpx::future<T> ready) -> T {
            return get_capture_result<ExPolicy>(HPX_MOVE(ready));
        });
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename T>
    std::vector<T> get_capture_results(std::vector<hpx::future<T>> operations)
    {
        bool const has_exceptions = hpx::wait_all_nothrow(operations);

        if (has_exceptions)
        {
            std::list<std::exception_ptr> errors;
            parallel::util::detail::handle_remote_exceptions<
                std::decay_t<ExPolicy>>::call(operations, errors);

            if (!errors.empty())
            {
                throw hpx::exception_list(HPX_MOVE(errors));
            }

            // Defensive fallback: an exceptional future was detected,
            // but the policy handler neither threw nor recorded it.
            for (auto& operation : operations)
            {
                if (operation.has_exception())
                {
                    operation.get();    // rethrow the exception
                }
            }

            HPX_UNREACHABLE;
        }

        std::vector<T> results;
        results.reserve(operations.size());

        for (auto& operation : operations)
        {
            results.push_back(operation.get());
        }

        return results;
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename T1, typename T2>
    std::pair<T1, T2> get_capture_results(
        hpx::future<T1> operation1, hpx::future<T2> operation2)
    {
        operation1.wait();
        operation2.wait();

        bool const exceptional1 = operation1.has_exception();
        bool const exceptional2 = operation2.has_exception();

        if (exceptional1 || exceptional2)
        {
            std::list<std::exception_ptr> errors;

            using exception_handler =
                parallel::util::detail::handle_remote_exceptions<
                    std::decay_t<ExPolicy>>;

            if (exceptional1)
            {
                exception_handler::call(operation1.get_exception_ptr(), errors);
            }

            if (exceptional2)
            {
                exception_handler::call(operation2.get_exception_ptr(), errors);
            }

            if (!errors.empty())
            {
                throw hpx::exception_list(HPX_MOVE(errors));
            }

            if (exceptional1)
            {
                operation1.get();
            }

            if (exceptional2)
            {
                operation2.get();
            }

            HPX_UNREACHABLE;
        }

        return {operation1.get(), operation2.get()};
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename T1, typename T2>
    std::pair<std::vector<T1>, std::vector<T2>> get_capture_results(
        std::vector<hpx::future<T1>> operations1,
        std::vector<hpx::future<T2>> operations2)
    {
        bool const exceptional1 = hpx::wait_all_nothrow(operations1);
        bool const exceptional2 = hpx::wait_all_nothrow(operations2);

        if (exceptional1 || exceptional2)
        {
            std::list<std::exception_ptr> errors;

            using exception_handler =
                parallel::util::detail::handle_remote_exceptions<
                    std::decay_t<ExPolicy>>;

            // Both groups have already completed. It is now safe for either
            // handler to propagate an exception.
            if (exceptional1)
            {
                exception_handler::call(operations1, errors);
            }

            if (exceptional2)
            {
                exception_handler::call(operations2, errors);
            }

            if (!errors.empty())
            {
                throw hpx::exception_list(HPX_MOVE(errors));
            }

            // Defensive fallback if the exception handler neither records nor
            // propagates an exceptional future.
            for (auto& operation : operations1)
            {
                operation.get();
            }

            for (auto& operation : operations2)
            {
                operation.get();
            }

            HPX_UNREACHABLE;
        }

        std::vector<T1> results1;
        results1.reserve(operations1.size());

        for (auto& operation : operations1)
        {
            results1.push_back(operation.get());
        }

        std::vector<T2> results2;
        results2.reserve(operations2.size());

        for (auto& operation : operations2)
        {
            results2.push_back(operation.get());
        }

        return {HPX_MOVE(results1), HPX_MOVE(results2)};
    }

    HPX_CXX_EXPORT template <typename LocalIterator>
    struct partition_range
    {
        hpx::id_type partition_id;
        LocalIterator first;
        LocalIterator last;
    };

    HPX_CXX_EXPORT template <typename RangeList1, typename RangeList2,
        typename OutIterator>
    struct capture_dispatch_chunk
    {
        std::size_t input1_size;
        std::size_t input2_size;

        RangeList1 ranges1;
        RangeList2 ranges2;

        OutIterator dest;
    };

    // Maximum estimated input payload assigned to one chunk group.
    //
    // Collection may temporarily hold both locality-grouped and reordered
    // buffers, so direct element storage can approach twice this value.
    // Container overhead and dynamic storage owned by elements are excluded.
    HPX_CXX_EXPORT inline constexpr std::size_t max_capture_batch_bytes =
        std::size_t{128} * 1024 * 1024;

    HPX_CXX_EXPORT template <typename Value1, typename Value2>
    constexpr std::size_t max_capture_batch_elements() noexcept
    {
        constexpr std::size_t element_bytes =
            (std::max) (sizeof(Value1), sizeof(Value2));

        constexpr std::size_t count = max_capture_batch_bytes / element_bytes;

        return (std::max) (std::size_t(1), count);
    }

    HPX_CXX_EXPORT template <typename LocalIterator>
    struct indexed_partition_range
    {
        std::size_t original_index;
        partition_range<LocalIterator> range;
    };

    HPX_CXX_EXPORT struct projected_value_target
    {
        std::size_t search_index;
        std::uint8_t operand_index;
    };

    HPX_CXX_EXPORT template <typename LocalIterator>
    struct projected_value_request
    {
        hpx::id_type partition_id;
        std::vector<projected_value_target> targets;
        LocalIterator position;
    };

    HPX_CXX_EXPORT template <typename Key>
    struct projected_value_result
    {
        static_assert(std::is_move_constructible_v<Key>,
            "The projected key type used by segmented merge must be "
            "move constructible.");

        std::vector<projected_value_target> targets;

        // Contains exactly one projected key.
        // Keeping the key in collection allows HPX
        // to use construction-aware deserialisation for Key
        std::vector<Key> values;
    };

    HPX_CXX_EXPORT struct collected_range_slice
    {
        std::size_t original_index;
        std::size_t offset;
        std::size_t size;
    };

    HPX_CXX_EXPORT template <typename Value>
    struct collected_partition_values
    {
        std::vector<Value> values;
        std::vector<collected_range_slice> slices;
    };
}    // namespace hpx::parallel::detail

namespace hpx::traits {

    // The results below hold vectors of the values next to vectors of
    // trivially copyable bookkeeping: they answer as the values do (Key and
    // Value are complete here, unlike the elements the vector's own answer
    // has to allow for).
    template <typename Key>
    struct needs_preprocessing<
        hpx::parallel::detail::projected_value_result<Key>>
      : std::bool_constant<needs_preprocessing_v<Key>>
    {
    };

    // get_projected_values returns a vector of them
    template <typename Key, typename Allocator>
    struct needs_preprocessing<std::vector<
        hpx::parallel::detail::projected_value_result<Key>, Allocator>>
      : std::bool_constant<needs_preprocessing_v<Key>>
    {
    };

    template <typename Value>
    struct needs_preprocessing<
        hpx::parallel::detail::collected_partition_values<Value>>
      : std::bool_constant<needs_preprocessing_v<Value>>
    {
    };
}    // namespace hpx::traits

namespace hpx::parallel::detail {

    HPX_CXX_EXPORT template <typename LocalIterator>
    struct locality_range_batch
    {
        hpx::id_type locality_id;

        hpx::id_type routing_partition_id;

        std::vector<indexed_partition_range<LocalIterator>> ranges;
    };

    HPX_CXX_EXPORT HPX_FORCEINLINE hpx::id_type get_partition_locality(
        hpx::id_type const& partition_id)
    {
        if (hpx::naming::detail::is_migratable(partition_id.get_gid()))
        {
            return hpx::get_colocation_id(hpx::launch::sync, partition_id);
        }

        return hpx::naming::get_locality_from_id(partition_id);
    }

    HPX_CXX_EXPORT template <typename Value, typename LocalIterator>
    struct transmitter
    {
        using indexed_range_type = indexed_partition_range<LocalIterator>;
        using range_list_type = std::vector<indexed_range_type>;
        using result_type = collected_partition_values<Value>;

        // Copy several partition-relative ranges into one transportable result.
        //
        // This function executes on the source locality. Each segmented local
        // iterator is converted into its raw local iterator before its values
        // are copied.
        //
        // The ranges can originate from different partitions, provided those
        // partitions are hosted by this locality. Their values are concatenated
        // into one vector to reduce the number of remote actions. For each
        // range, a slice records its original index, offset, and size so
        // collect_range can restore the caller's original range order after
        // receiving locality-batched results.

        static result_type send_values(range_list_type ranges)
        {
            using iterator_traits =
                hpx::traits::segmented_local_iterator_traits<LocalIterator>;

            result_type result;
            result.slices.reserve(ranges.size());

            std::size_t const total_size =
                std::accumulate(ranges.begin(), ranges.end(), std::size_t{0},
                    [](std::size_t size, auto const& indexed_range) {
                        auto const& range = indexed_range.range;

                        return size +
                            static_cast<std::size_t>(
                                std::distance(range.first, range.last));
                    });

            result.values.reserve(total_size);

            for (auto& indexed_range : ranges)
            {
                auto& range = indexed_range.range;

                auto raw_first = iterator_traits::local(HPX_MOVE(range.first));
                auto raw_last = iterator_traits::local(HPX_MOVE(range.last));

                std::size_t const offset = result.values.size();

                result.values.insert(result.values.end(), raw_first, raw_last);

                std::size_t const size = result.values.size() - offset;

                result.slices.emplace_back(
                    indexed_range.original_index, offset, size);
            }
            return result;
        }
    };

    HPX_CXX_EXPORT template <typename Value, typename LocalIterator>
    struct send_values_action
      : hpx::actions::make_action<
            collected_partition_values<Value> (*)(
                std::vector<indexed_partition_range<LocalIterator>>),
            &transmitter<Value, LocalIterator>::send_values,
            send_values_action<Value, LocalIterator>>::type
    {
    };

    // Invoke send_values on the locality hosting routing_partition_id.
    //
    // routing_partition_id is used only to route the action to the correct
    // source locality. The action receives all ranges that were grouped for
    // that locality and returns their copied values asynchronously.

    HPX_CXX_EXPORT template <typename Value, typename LocalIterator>
    hpx::future<collected_partition_values<Value>> capture_async(
        hpx::id_type const& routing_partition_id,
        std::vector<indexed_partition_range<LocalIterator>> ranges)
    {
        send_values_action<Value, LocalIterator> act;

        return hpx::async(
            act, hpx::colocated(routing_partition_id), HPX_MOVE(ranges));
    }

    template <typename InputLocal, typename OutputLocal>
    struct captured_copy
      : algorithm<captured_copy<InputLocal, OutputLocal>, std::size_t>
    {
        using output_traits =
            hpx::traits::segmented_local_iterator_traits<OutputLocal>;
        using raw_output_iterator = typename output_traits::local_raw_iterator;
        using value_type =
            typename std::iterator_traits<InputLocal>::value_type;

        captured_copy()
          : algorithm<captured_copy<InputLocal, OutputLocal>, std::size_t>(
                "captured_copy")
        {
        }

        template <typename ExPolicy>
        static std::size_t sequential(ExPolicy policy,
            std::vector<value_type> values, raw_output_iterator dest)
        {
            return invoke(HPX_MOVE(policy), HPX_MOVE(values), HPX_MOVE(dest),
                std::true_type{});
        }

        template <typename ExPolicy>
        static std::size_t parallel(ExPolicy policy,
            std::vector<value_type> values, raw_output_iterator dest)
        {
            return invoke(HPX_MOVE(policy), HPX_MOVE(values), HPX_MOVE(dest),
                std::false_type{});
        }

    private:
        template <typename ExPolicy, typename IsSeq>
        static std::size_t invoke(ExPolicy policy,
            std::vector<value_type> values, raw_output_iterator dest, IsSeq)
        {
            using raw_input_iterator =
                typename hpx::traits::segmented_local_iterator_traits<
                    InputLocal>::local_raw_iterator;
            constexpr bool const_input =
                std::is_const_v<std::remove_reference_t<typename std::
                        iterator_traits<raw_input_iterator>::reference>>;
            auto input = [&]() {
                if constexpr (const_input)
                    return values.cbegin();
                else
                    return values.begin();
            }();
            auto end = [&]() {
                if constexpr (const_input)
                    return values.cend();
                else
                    return values.end();
            }();
            using local_result =
                util::in_out_result<decltype(input), raw_output_iterator>;
            copy<local_result>{}.call2(policy(hpx::execution::non_task),
                IsSeq{}, input, end, HPX_MOVE(dest));
            return values.size();
        }
    };

    HPX_CXX_EXPORT template <typename Value, typename LocalIterator>
    struct move_transmitter
    {
        using indexed_range_type = indexed_partition_range<LocalIterator>;
        using range_list_type = std::vector<indexed_range_type>;
        using result_type = collected_partition_values<Value>;

        static result_type send_values(range_list_type ranges)
        {
            using iterator_traits =
                hpx::traits::segmented_local_iterator_traits<LocalIterator>;

            result_type result;
            result.slices.reserve(ranges.size());

            for (auto& indexed_range : ranges)
            {
                auto& range = indexed_range.range;
                auto raw_first = iterator_traits::local(HPX_MOVE(range.first));
                auto raw_last = iterator_traits::local(HPX_MOVE(range.last));
                std::size_t const offset = result.values.size();

                result.values.reserve(result.values.size() +
                    static_cast<std::size_t>(
                        std::distance(raw_first, raw_last)));
                std::move(
                    raw_first, raw_last, std::back_inserter(result.values));

                result.slices.emplace_back(indexed_range.original_index, offset,
                    result.values.size() - offset);
            }
            return result;
        }
    };

    HPX_CXX_EXPORT template <typename Value, typename LocalIterator>
    struct move_values_action
      : hpx::actions::make_action<
            collected_partition_values<Value> (*)(
                std::vector<indexed_partition_range<LocalIterator>>),
            &move_transmitter<Value, LocalIterator>::send_values,
            move_values_action<Value, LocalIterator>>::type
    {
    };

    HPX_CXX_EXPORT template <typename Value, typename LocalIterator>
    hpx::future<collected_partition_values<Value>> capture_move_async(
        hpx::id_type const& routing_partition_id,
        std::vector<indexed_partition_range<LocalIterator>> ranges)
    {
        move_values_action<Value, LocalIterator> act;

        return hpx::async(
            act, hpx::colocated(routing_partition_id), HPX_MOVE(ranges));
    }

    // handle the case of different localities
    //
    // ConstInput tells whether the second range has const elements: the
    // comparison then sees the captured values as const as well, as it does
    // when both ranges are on the same locality
    HPX_CXX_EXPORT template <typename Algo, bool ConstInput = false>
    struct captured_comparison
      : algorithm<captured_comparison<Algo, ConstInput>,
            typename Algo::result_type>
    {
        constexpr captured_comparison() noexcept
          : algorithm<captured_comparison, typename Algo::result_type>(
                "captured_comparison")
        {
        }
        /// Compare the local range with the captured values sequentially.
        /// Complete the comparison before returning so the captured values
        /// are alive until all comparisons complete
        template <typename ExPolicy, typename Iterator, typename Values,
            typename Pred>
        static typename Algo::result_type sequential(ExPolicy policy, Algo algo,
            Iterator first, Iterator last, Values values, Pred pred)
        {
            return algo.call2(policy(hpx::execution::non_task),
                std::true_type(), first, last, begin(values), pred);
        }

        template <typename ExPolicy, typename Iterator, typename Values,
            typename Pred>
        static typename Algo::result_type parallel(ExPolicy policy, Algo algo,
            Iterator first, Iterator last, Values values, Pred pred)
        {
            return algo.call2(policy(hpx::execution::non_task),
                std::false_type(), first, last, begin(values), pred);
        }

    private:
        template <typename Values>
        static auto begin(Values& values) noexcept
        {
            if constexpr (ConstInput)
                return values.cbegin();
            else
                return values.begin();
        }
    };

    HPX_CXX_EXPORT template <typename Algo, typename ExPolicy, typename IsSeq,
        typename Iterator1, typename Iterator2, typename Pred>
    hpx::future<typename Algo::result_type> dispatch_comparison_async(
        hpx::id_type const& id1, hpx::id_type const& id2, bool same_locality,
        Algo algo, ExPolicy policy, IsSeq is_seq, Iterator1 first1,
        Iterator1 last1, Iterator2 first2, Pred pred)
    {
        // same locality
        if (same_locality)
        {
            return dispatch_async(id1, HPX_MOVE(algo), HPX_MOVE(policy), is_seq,
                first1, last1, first2, HPX_MOVE(pred));
        }

        // different localities
        using value_type = typename std::iterator_traits<Iterator2>::value_type;
        using raw_iterator2 =
            typename hpx::traits::segmented_local_iterator_traits<
                Iterator2>::local_raw_iterator;
        constexpr bool const_input = std::is_const_v<std::remove_reference_t<
            typename std::iterator_traits<raw_iterator2>::reference>>;

        std::vector<indexed_partition_range<Iterator2>> ranges = {{0,
            {id2, first2, std::next(first2, std::distance(first1, last1))}}};

        auto values = capture_async<value_type>(id2, HPX_MOVE(ranges));
        return HPX_MOVE(values).then(
            [id1, algo = HPX_MOVE(algo), policy = HPX_MOVE(policy), is_seq,
                first1, last1, pred = HPX_MOVE(pred)](
                hpx::future<collected_partition_values<value_type>>
                    ready) mutable {
                auto captured = get_capture_result<ExPolicy>(HPX_MOVE(ready));

                // compare A's chunk with captured values
                return dispatch_async(id1,
                    captured_comparison<Algo, const_input>(), HPX_MOVE(policy),
                    is_seq, HPX_MOVE(algo), first1, last1,
                    HPX_MOVE(captured.values), HPX_MOVE(pred));
            });
    }

    HPX_CXX_EXPORT template <typename Algo, typename ExPolicy, typename IsSeq,
        typename Iterator1, typename Iterator2, typename Pred>
    hpx::future<typename Algo::result_type> dispatch_comparison_async(
        hpx::id_type const& id1, hpx::id_type const& id2, Algo algo,
        ExPolicy policy, IsSeq is_seq, Iterator1 first1, Iterator1 last1,
        Iterator2 first2, Pred pred)
    {
        return dispatch_comparison_async(id1, id2,
            get_partition_locality(id1) == get_partition_locality(id2),
            HPX_MOVE(algo), HPX_MOVE(policy), is_seq, first1, last1, first2,
            HPX_MOVE(pred));
    }

    HPX_CXX_EXPORT template <typename Key, typename LocalIterator,
        typename Proj>
    struct projected_value_collector
    {
        using request_type = projected_value_request<LocalIterator>;
        using result_type = projected_value_result<Key>;

        // Evaluate a projection for each requested diagonal-search position.
        //
        // This function executes on the source locality. It converts every
        // transported segmented local iterator into a raw local iterator,
        // dereferences it, and applies the projection locally. Only the
        // projected key is returned.
        //
        // Each result retains all targets that requested the same position. The
        // key is stored in a single-element vector so HPX's collection
        // deserializer can use construction-aware deserialization for
        // non-default-constructible key types.

        static std::vector<result_type> get_values(
            std::vector<request_type> requests, Proj projection)
        {
            using local_traits =
                hpx::traits::segmented_local_iterator_traits<LocalIterator>;

            std::vector<result_type> results;
            results.reserve(requests.size());

            for (auto& request : requests)
            {
                auto raw_position =
                    local_traits::local(HPX_MOVE(request.position));
                Key value = HPX_INVOKE(projection, *raw_position);

                std::vector<Key> values;
                values.reserve(1);
                values.emplace_back(HPX_MOVE(value));

                results.emplace_back(
                    result_type{HPX_MOVE(request.targets), HPX_MOVE(values)});
            }

            return results;
        }
    };

    HPX_CXX_EXPORT template <typename Key, typename LocalIterator,
        typename Proj>
    struct get_projected_values_action
      : hpx::actions::make_action<
            std::vector<projected_value_result<Key>> (*)(
                std::vector<projected_value_request<LocalIterator>>, Proj),
            &projected_value_collector<Key, LocalIterator, Proj>::get_values,
            get_projected_values_action<Key, LocalIterator, Proj>>::type
    {
    };

    // Fetch projected diagonal-search keys from a source locality.
    //
    // All requests in the vector belong to the locality identified through
    // routing_partition_id. The projection is transported with the action and
    // is evaluated next to the partition data, avoiding transport of complete
    // input elements.
    //
    // Remote exceptions are normalized according to ExPolicy before the
    // returned future is made ready.

    HPX_CXX_EXPORT template <typename ExPolicy, typename Key,
        typename LocalIterator, typename Proj>
    hpx::future<std::vector<projected_value_result<Key>>>
    capture_projected_values_async(hpx::id_type const& routing_partition_id,
        std::vector<projected_value_request<LocalIterator>> requests,
        Proj&& projection)
    {
        using projection_type = std::decay_t<Proj>;

        get_projected_values_action<Key, LocalIterator, projection_type> act;

        return handle_capture_exceptions<ExPolicy>(
            hpx::async(act, hpx::colocated(routing_partition_id),
                HPX_MOVE(requests), HPX_FORWARD(Proj, projection)));
    }

    // Decompose the global half-open range [first, last) into partition-local
    // ranges suitable for action transport.
    //
    // The first and last partition can contribute partial ranges, while every
    // intermediate partition contributes its complete local range. Empty local
    // ranges are omitted.
    //
    // std::prev(last) is used to identify the partition containing the final
    // element because last may be the global end sentinel and may not belong to
    // an accessible partition. Incrementing its local iterator reconstructs the
    // correct local half-open end position.

    HPX_CXX_EXPORT template <typename Iterator>
    auto make_partition_ranges(Iterator first, Iterator last)
    {
        using traits = hpx::traits::segmented_iterator_traits<Iterator>;

        using segment_iterator = traits::segment_iterator;
        using local_iterator = traits::local_iterator;

        using range_type = partition_range<local_iterator>;

        std::vector<range_type> ranges;

        if (first == last)
        {
            return ranges;
        }

        Iterator final_element = std::prev(last);
        segment_iterator seg_first = traits::segment(first);
        segment_iterator seg_last = traits::segment(final_element);

        auto const segment_count =
            static_cast<std::size_t>(std::distance(seg_first, seg_last) + 1);

        ranges.reserve(segment_count);

        local_iterator local_first = traits::local(first);
        local_iterator final_last = traits::local(final_element);
        ++final_last;

        auto append_range = [&](segment_iterator const& segment,
                                local_iterator range_first,
                                local_iterator range_last) {
            if (range_first != range_last)
            {
                ranges.emplace_back(traits::get_id(segment),
                    HPX_MOVE(range_first), HPX_MOVE(range_last));
            }
        };

        if (seg_first == seg_last)
        {
            append_range(
                seg_first, HPX_MOVE(local_first), HPX_MOVE(final_last));

            return ranges;
        }

        append_range(seg_first, HPX_MOVE(local_first), traits::end(seg_first));

        segment_iterator segment = seg_first;

        for (++segment; segment != seg_last; ++segment)
        {
            append_range(segment, traits::begin(segment), traits::end(segment));
        }

        append_range(seg_last, traits::begin(seg_last), HPX_MOVE(final_last));

        return ranges;
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename IsSeq>
    struct range_collector
    {
        using policy_type = std::decay_t<ExPolicy>;
        using is_seq = std::decay_t<IsSeq>;

        // Obtain all requested values belonging to one source locality.
        //
        // If the source and destination are the same locality, the values are
        // copied directly without creating a distributed action. Sequenced
        // execution performs that copy immediately; parallel execution
        // schedules it as a local HPX task.
        //
        // Otherwise, capture_async sends one action to the source locality. The
        // return type is always a future so local and remote collection use one
        // interface.

        template <typename Value, typename LocalIterator>
        static hpx::future<collected_partition_values<Value>>
        get_partition_values(hpx::id_type const& destination_locality,
            hpx::id_type const& source_locality,
            hpx::id_type const& routing_partition_id,
            std::vector<indexed_partition_range<LocalIterator>> ranges)
        {
            using result_type = collected_partition_values<Value>;

            if (source_locality == destination_locality)
            {
                auto copy_values =
                    [ranges = HPX_MOVE(ranges)]() mutable -> result_type {
                    return transmitter<Value, LocalIterator>::send_values(
                        HPX_MOVE(ranges));
                };

                if constexpr (is_seq::value)
                {
                    return hpx::make_ready_future(copy_values());
                }
                else
                {
                    return hpx::async(HPX_MOVE(copy_values));
                }
            }

            return capture_async<Value, LocalIterator>(
                routing_partition_id, HPX_MOVE(ranges));
        }

        // Collect a logical input range that may span partitions and
        // localities.
        //
        // The incoming partition ranges are first grouped by their hosting
        // locality. Every locality is contacted at most once for this
        // collection operation.
        //
        // For sequenced execution, locality groups are collected one after
        // another. For parallel execution, all locality requests are launched
        // before waiting, allowing communication and local copies to overlap.
        //
        // Because locality grouping changes range order, each returned slice is
        // mapped back to its original range index. The final vector is then
        // assembled in the same order as the original global input range.
        //
        // batch_results temporarily owns the locality-grouped receive buffers
        // while values owns the final reordered buffer. This means reassembly
        // temporarily requires both representations to remain alive.

        template <typename Value, typename LocalIterator>
        static std::vector<Value> collect_range(
            std::vector<partition_range<LocalIterator>> ranges)
        {
            using values_type = std::vector<Value>;
            using indexed_range_type = indexed_partition_range<LocalIterator>;
            using batch_type = locality_range_batch<LocalIterator>;
            using collected_type = collected_partition_values<Value>;

            if (ranges.empty())
            {
                return values_type{};
            }

            std::size_t const number_of_ranges = ranges.size();

            hpx::id_type const destination_locality = hpx::find_here();

            std::vector<batch_type> batches;
            batches.reserve(ranges.size());

            for (std::size_t index = 0; index != ranges.size(); ++index)
            {
                auto& range = ranges[index];

                hpx::id_type const source_locality =
                    get_partition_locality(range.partition_id);

                auto batch = std::find_if(batches.begin(), batches.end(),
                    [&source_locality](batch_type const& candidate) {
                        return candidate.locality_id == source_locality;
                    });

                if (batch == batches.end())
                {
                    batches.emplace_back(
                        batch_type{source_locality, range.partition_id, {}});

                    batch = std::prev(batches.end());
                }

                batch->ranges.emplace_back(
                    indexed_range_type{index, HPX_MOVE(range)});
            }

            std::vector<collected_type> batch_results;

            if constexpr (is_seq::value)
            {
                batch_results.reserve(batches.size());

                for (auto& batch : batches)
                {
                    batch_results.emplace_back(get_partition_values<Value>(
                        destination_locality, batch.locality_id,
                        batch.routing_partition_id, HPX_MOVE(batch.ranges))
                            .get());
                }
            }
            else
            {
                std::vector<hpx::future<collected_type>> batch_futures;

                batch_futures.reserve(batches.size());

                try
                {
                    for (auto& batch : batches)
                    {
                        batch_futures.emplace_back(
                            get_partition_values<Value>(destination_locality,
                                batch.locality_id, batch.routing_partition_id,
                                HPX_MOVE(batch.ranges)));
                    }
                }
                catch (...)
                {
                    // Ensure all successfully launched input collections finish
                    // before their buffers and associated state are destroyed.
                    (void) hpx::wait_all_nothrow(batch_futures);
                    throw;
                }

                batch_results =
                    get_capture_results<policy_type>(HPX_MOVE(batch_futures));
            }

            // A single locality batch preserves the original range order, so its
            // receive buffer can be returned directly without reassembly.
            if (batch_results.size() == 1)
            {
                return HPX_MOVE(batch_results.front().values);
            }

            struct range_location
            {
                std::size_t batch_index;
                std::size_t offset;
                std::size_t size;
            };

            constexpr std::size_t invalid_index =
                (std::numeric_limits<std::size_t>::max)();

            std::vector<range_location> locations(
                number_of_ranges, range_location{invalid_index, 0, 0});

            std::size_t total_size = 0;

            for (std::size_t batch_index = 0;
                batch_index != batch_results.size(); ++batch_index)
            {
                auto const& result = batch_results[batch_index];

                total_size += result.values.size();

                for (auto const& slice : result.slices)
                {
                    HPX_ASSERT(slice.original_index < locations.size());

                    auto& location = locations[slice.original_index];

                    HPX_ASSERT(location.batch_index == invalid_index);

                    location =
                        range_location{batch_index, slice.offset, slice.size};
                }
            }

            values_type values;
            values.reserve(total_size);

            for (auto const& location : locations)
            {
                HPX_ASSERT(location.batch_index != invalid_index);

                HPX_ASSERT(location.batch_index < batch_results.size());

                auto& source = batch_results[location.batch_index].values;

                HPX_ASSERT(location.offset < source.size());
                HPX_ASSERT(location.offset + location.size <= source.size());

                auto first = source.begin() + location.offset;

                auto last = first + location.size;

                values.insert(values.end(), std::make_move_iterator(first),
                    std::make_move_iterator(last));
            }

            return values;
        }
    };

    HPX_CXX_EXPORT template <typename OutputIterator, typename IsSeq,
        typename Dispatcher, typename Algo, typename ExPolicy,
        typename... CallArgs>
    HPX_FORCEINLINE parallel::util::detail::algorithm_result_t<ExPolicy,
        std::decay_t<OutputIterator>>
    invoke_capture_dispatcher(
        Algo const& algo, ExPolicy policy, CallArgs&&... args)
    {
        using output_iterator = std::decay_t<OutputIterator>;

        auto complete_result = [&]() {
            if constexpr (std::decay_t<IsSeq>::value)
            {
                return Dispatcher::sequential(
                    algo, HPX_MOVE(policy), HPX_FORWARD(CallArgs, args)...);
            }
            else
            {
                return Dispatcher::parallel(
                    algo, HPX_MOVE(policy), HPX_FORWARD(CallArgs, args)...);
            }
        }();

        auto get_output = [](auto&& value) -> output_iterator {
            return HPX_MOVE(value.out);
        };

        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            return hpx::make_future<output_iterator>(
                HPX_MOVE(complete_result), HPX_MOVE(get_output));
        }
        else
        {
            return get_output(HPX_MOVE(complete_result));
        }
    }

    HPX_CXX_EXPORT template <typename Value1, typename Value2, typename Chunk,
        typename Algo, typename ExPolicy, typename IsSeq, typename... Args>
    struct batch_receiver
    {
        using chunk_type = std::decay_t<Chunk>;
        using chunk_list_type = std::vector<chunk_type>;

        using values_type1 = std::vector<Value1>;
        using values_type2 = std::vector<Value2>;

        using buffer_iterator1 = values_type1::iterator;
        using buffer_iterator2 = values_type2::iterator;

        using output_iterator = decltype(std::declval<chunk_type>().dest);

        using batch_result_type = std::vector<output_iterator>;

        using chunk_result_type =
            parallel::util::detail::algorithm_result_t<ExPolicy,
                output_iterator>;

        using result_type = parallel::util::detail::algorithm_result_t<ExPolicy,
            batch_result_type>;

        using is_seq = std::decay_t<IsSeq>;

        using range_list1_type =
            std::decay_t<decltype(std::declval<chunk_type>().ranges1)>;

        using range_list2_type =
            std::decay_t<decltype(std::declval<chunk_type>().ranges2)>;

        using output_traits =
            hpx::traits::segmented_local_iterator_traits<output_iterator>;

        template <typename Value>
        static std::size_t estimate_input_bytes(std::size_t count) noexcept
        {
            constexpr std::size_t maximum =
                (std::numeric_limits<std::size_t>::max)();

            if (count > maximum / sizeof(Value))
            {
                return maximum;
            }

            return count * sizeof(Value);
        }

        static std::size_t estimate_chunk_bytes(
            chunk_type const& chunk) noexcept
        {
            constexpr std::size_t maximum =
                (std::numeric_limits<std::size_t>::max)();

            std::size_t const bytes1 =
                estimate_input_bytes<Value1>(chunk.input1_size);
            std::size_t const bytes2 =
                estimate_input_bytes<Value2>(chunk.input2_size);

            if (bytes1 > maximum - bytes2)
            {
                return maximum;
            }

            return bytes1 + bytes2;
        }

        static std::vector<chunk_list_type> make_byte_batches(
            chunk_list_type chunks)
        {
            HPX_ASSERT(!chunks.empty());

            std::vector<chunk_list_type> batches;
            chunk_list_type current;
            std::size_t current_bytes = 0;

            for (auto& chunk : chunks)
            {
                std::size_t const chunk_bytes = estimate_chunk_bytes(chunk);

                bool const exceeds_limit = !current.empty() &&
                    (current_bytes > max_capture_batch_bytes ||
                        chunk_bytes > max_capture_batch_bytes - current_bytes);

                if (exceeds_limit)
                {
                    batches.push_back(HPX_MOVE(current));
                    current = chunk_list_type{};
                    current_bytes = 0;
                }

                if (current_bytes >
                    (std::numeric_limits<std::size_t>::max)() - chunk_bytes)
                {
                    current_bytes = (std::numeric_limits<std::size_t>::max)();
                }
                else
                {
                    current_bytes += chunk_bytes;
                }

                current.push_back(HPX_MOVE(chunk));
            }

            if (!current.empty())
            {
                batches.push_back(HPX_MOVE(current));
            }

            HPX_ASSERT(!batches.empty());

            return batches;
        }

        template <typename... CallArgs>
        static auto invoke_dispatcher(
            Algo const&, ExPolicy policy, CallArgs&&... args)
        {
            // output iterator without the shared_ptr to the partition
            using plain_iterator = std::decay_t<decltype(output_traits::local(
                std::declval<output_iterator>())
                    .base())>;

            using plain_algorithm =
                typename std::decay_t<Algo>::template rebind<plain_iterator>;

            using dispatcher_type = dispatcher<plain_algorithm, ExPolicy,
                buffer_iterator1, buffer_iterator1, buffer_iterator2,
                buffer_iterator2, plain_iterator, std::decay_t<Args>...>;

            return invoke_capture_dispatcher<plain_iterator, is_seq,
                dispatcher_type>(plain_algorithm{}, HPX_MOVE(policy),
                HPX_FORWARD(CallArgs, args)...);
        }

        // Copy the only non-empty input of a merge chunk into its destination.
        //
        // The destination's segmented local iterator is converted into a raw
        // iterator before calling policy-aware hpx::copy. Consequently seq,
        // par, seq(task), and par(task) retain their normal execution behavior.
        //
        // The returned raw destination iterator is converted back into a
        // transportable segmented local iterator. Task-policy conversion is
        // performed in a continuation so the operation remains asynchronous.

        template <typename InputIterator>
        static chunk_result_type copy_chunk(ExPolicy policy,
            InputIterator first, InputIterator last, output_iterator dest)
        {
            // raw_dest keeps the partition alive, plain_dest does the work
            auto raw_dest = output_traits::local(HPX_MOVE(dest));
            auto plain_dest = raw_dest.base();

            auto result = hpx::copy(policy, first, last, plain_dest);

            if constexpr (hpx::is_async_execution_policy_v<
                              std::decay_t<ExPolicy>>)
            {
                return result.then([raw_dest, plain_dest](auto ready) {
                    return output_traits::remote(
                        raw_dest + (ready.get() - plain_dest));
                });
            }
            else
            {
                return output_traits::remote(raw_dest + (result - plain_dest));
            }
        }

        // Execute the operation represented by one destination chunk.
        //
        // If one captured input range is empty, merge reduces to copying the
        // other range. If both ranges contain values, the policy-aware merge
        // dispatcher is invoked.
        //
        // The two input iterator pairs refer into captured vectors whose
        // lifetime is maintained by the surrounding invoke_chunks operation.

        template <typename... CallArgs>
        static chunk_result_type invoke_chunk(Algo const& algo, ExPolicy policy,
            buffer_iterator1 first1, buffer_iterator1 last1,
            buffer_iterator2 first2, buffer_iterator2 last2,
            output_iterator dest, CallArgs&&... args)
        {
            if constexpr (Algo::copy_empty_chunks)
            {
                if (first1 == last1)
                {
                    return copy_chunk(policy, first2, last2, HPX_MOVE(dest));
                }

                if (first2 == last2)
                {
                    return copy_chunk(policy, first1, last1, HPX_MOVE(dest));
                }
            }

            // raw_dest keeps the partition alive, plain_dest does the work
            auto raw_dest = output_traits::local(HPX_MOVE(dest));
            auto plain_dest = raw_dest.base();

            auto result =
                invoke_dispatcher(algo, HPX_MOVE(policy), first1, last1, first2,
                    last2, plain_dest, HPX_FORWARD(CallArgs, args)...);

            if constexpr (hpx::is_async_execution_policy_v<
                              std::decay_t<ExPolicy>>)
            {
                return result.then([raw_dest, plain_dest](auto ready) {
                    return output_traits::remote(
                        raw_dest + (ready.get() - plain_dest));
                });
            }
            else
            {
                return output_traits::remote(raw_dest + (result - plain_dest));
            }
        }

        // Execute the destination chunks in their original order.
        //
        // A synchronous sequenced policy invokes every chunk directly and
        // appends its returned output iterator.
        //
        // For a sequenced task policy, futures are chained so that the next
        // chunk does not start until the previous chunk completes. The captured
        // vectors are held by the continuations because every chunk iterator
        // refers into those vectors.

        static result_type invoke_chunks_sequential(Algo const& algo,
            ExPolicy policy, chunk_list_type chunks,
            std::shared_ptr<values_type1> values1,
            std::shared_ptr<values_type2> values2, Args... args)
        {
            using policy_type = std::decay_t<ExPolicy>;

            static constexpr bool is_task_policy =
                hpx::is_async_execution_policy_v<policy_type>;

            if constexpr (!is_task_policy)
            {
                batch_result_type results;
                results.reserve(chunks.size());

                for_each_chunk(chunks, values1, values2,
                    [&](auto first1, auto last1, auto first2, auto last2,
                        output_iterator dest) {
                        results.emplace_back(invoke_chunk(algo, policy, first1,
                            last1, first2, last2, HPX_MOVE(dest), args...));
                    });

                return results;
            }
            else
            {
                hpx::future<batch_result_type> operation =
                    hpx::make_ready_future(batch_result_type{});

                for_each_chunk(chunks, values1, values2,
                    [&](auto first1, auto last1, auto first2, auto last2,
                        output_iterator dest) {
                        operation = HPX_MOVE(operation).then(
                            [algorithm = algo, operation_policy = policy,
                                first1, last1, first2, last2,
                                dest = HPX_MOVE(dest), values1, values2,
                                ... operation_args = args](
                                hpx::future<batch_result_type> previous) mutable
                                -> hpx::future<batch_result_type> {
                                auto results = previous.get();

                                auto chunk_operation =
                                    batch_receiver::invoke_chunk(algorithm,
                                        HPX_MOVE(operation_policy), first1,
                                        last1, first2, last2, HPX_MOVE(dest),
                                        HPX_MOVE(operation_args)...);

                                return HPX_MOVE(chunk_operation)
                                    .then([results = HPX_MOVE(results), values1,
                                              values2](
                                              hpx::future<output_iterator>
                                                  ready) mutable
                                              -> batch_result_type {
                                        results.push_back(ready.get());

                                        return HPX_MOVE(results);
                                    });
                            });
                    });
                return operation;
            }
        }

        // Execute independent destination chunks concurrently.
        //
        // Each chunk writes to a disjoint destination range. For a task policy,
        // invoke_chunk already returns a future. For a non-task parallel
        // policy, each synchronous invoke_chunk call is placed in a separate
        // HPX task.
        //
        // when_all observes completion of every chunk, and get_capture_results
        // aggregates policy-dependent exceptions instead of losing failures
        // from later chunks. Capturing values1 and values2 keeps all input
        // iterators valid until every operation completes.
        static result_type invoke_chunks_parallel(Algo const& algo,
            ExPolicy policy, chunk_list_type chunks,
            std::shared_ptr<values_type1> values1,
            std::shared_ptr<values_type2> values2, Args... args)
        {
            using policy_type = std::decay_t<ExPolicy>;

            static constexpr bool is_task_policy =
                hpx::is_async_execution_policy_v<policy_type>;

            std::vector<hpx::future<output_iterator>> operations;

            operations.reserve(chunks.size());

            try
            {
                for_each_chunk(chunks, values1, values2,
                    [&](auto first1, auto last1, auto first2, auto last2,
                        output_iterator dest) {
                        if constexpr (is_task_policy)
                        {
                            operations.push_back(batch_receiver::invoke_chunk(
                                algo, policy, first1, last1, first2, last2,
                                HPX_MOVE(dest), args...));
                        }
                        else
                        {
                            operations.push_back(hpx::async(
                                [algorithm = algo, operation_policy = policy,
                                    first1, last1, first2, last2,
                                    dest = HPX_MOVE(dest), values1, values2,
                                    ... operation_args =
                                        args]() mutable -> output_iterator {
                                    return batch_receiver::invoke_chunk(
                                        algorithm, HPX_MOVE(operation_policy),
                                        first1, last1, first2, last2,
                                        HPX_MOVE(dest),
                                        HPX_MOVE(operation_args)...);
                                }));
                        }
                    });
            }
            catch (...)
            {
                // Earlier chunk operations write to disjoint destination ranges,
                // but they must all finish before this function reports failure.
                (void) hpx::wait_all_nothrow(operations);
                throw;
            }

            HPX_ASSERT(!operations.empty());

            auto complete =
                hpx::when_all(HPX_MOVE(operations))
                    .then([values1, values2](
                              auto ready) mutable -> batch_result_type {
                        return get_capture_results<policy_type>(ready.get());
                    });

            if constexpr (is_task_policy)
            {
                return complete;
            }
            else
            {
                return complete.get();
            }
        }

        // Validate and execute one complete destination-locality chunk batch.
        //
        // The collected input-vector sizes are checked against the input sizes
        // recorded in the chunk metadata before any iterator offsets are
        // formed. IsSeq then selects the ordered or concurrent chunk-execution
        // implementation.

        static result_type invoke_chunks(Algo const& algo, ExPolicy policy,
            chunk_list_type chunks, std::shared_ptr<values_type1> values1,
            std::shared_ptr<values_type2> values2, Args... args)
        {
            HPX_ASSERT(!chunks.empty());

            validate_chunk_sizes(chunks, values1->size(), values2->size());

            if constexpr (is_seq::value)
            {
                return invoke_chunks_sequential(algo, HPX_MOVE(policy),
                    HPX_MOVE(chunks), HPX_MOVE(values1), HPX_MOVE(values2),
                    HPX_MOVE(args)...);
            }
            else
            {
                return invoke_chunks_parallel(algo, HPX_MOVE(policy),
                    HPX_MOVE(chunks), HPX_MOVE(values1), HPX_MOVE(values2),
                    HPX_MOVE(args)...);
            }
        }

        static void validate_chunk_sizes(
            chunk_list_type const& chunks, std::size_t size1, std::size_t size2)
        {
            std::size_t expected_size1 = 0;
            std::size_t expected_size2 = 0;

            for (auto const& chunk : chunks)
            {
                if (expected_size1 > size1 ||
                    chunk.input1_size > size1 - expected_size1 ||
                    expected_size2 > size2 ||
                    chunk.input2_size > size2 - expected_size2)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "batch_receiver::validate_chunk_sizes",
                        "collected input sizes do not match chunk metadata");
                }

                expected_size1 += chunk.input1_size;
                expected_size2 += chunk.input2_size;
            }

            if (expected_size1 != size1 || expected_size2 != size2)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "batch_receiver::validate_chunk_sizes",
                    "collected input sizes do not match chunk metadata");
            }
        }

        // Map chunk metadata to concrete iterator ranges in the captured
        // vectors.
        //
        // Chunks store input sizes rather than iterators because their values
        // have not yet been captured when the chunks are created. This function
        // maintains one running offset per input vector and reconstructs each
        // chunk's two half-open iterator ranges.
        //
        // Chunks are visited in order, and their destination iterators are
        // moved to the supplied callable because each destination is consumed
        // exactly once.

        template <typename F>
        static void for_each_chunk(chunk_list_type& chunks,
            std::shared_ptr<values_type1> const& values1,
            std::shared_ptr<values_type2> const& values2, F&& f)
        {
            std::size_t offset1 = 0;
            std::size_t offset2 = 0;

            for (auto& chunk : chunks)
            {
                auto first1 = values1->begin() + offset1;
                auto first2 = values2->begin() + offset2;

                offset1 += chunk.input1_size;
                offset2 += chunk.input2_size;

                HPX_INVOKE(f, first1, values1->begin() + offset1, first2,
                    values2->begin() + offset2, HPX_MOVE(chunk.dest));
            }
        }

        // Move one input's partition ranges from every chunk into one ordered
        // list.
        //
        // Flattening allows collect_range to coalesce requests by source
        // locality across all chunks in the destination batch. Range order
        // remains chunk order, which lets for_each_chunk later reconstruct
        // chunk boundaries from the stored input sizes.
        //
        // The destination vector reserves the complete number of ranges before
        // moving them, avoiding repeated allocation during flattening.

        template <typename RangeList, typename GetRanges>
        static RangeList flatten_ranges(
            chunk_list_type& chunks, GetRanges&& get_ranges)
        {
            RangeList ranges;

            std::size_t count = 0;
            for (auto const& chunk : chunks)
            {
                count += HPX_INVOKE(get_ranges, chunk).size();
            }

            ranges.reserve(count);

            for (auto& chunk : chunks)
            {
                auto&& chunk_ranges = HPX_INVOKE(get_ranges, chunk);
                ranges.insert(ranges.end(),
                    std::make_move_iterator(chunk_ranges.begin()),
                    std::make_move_iterator(chunk_ranges.end()));
            }

            return ranges;
        }

        template <typename Value, typename RangeList>
        static hpx::future<std::vector<Value>> collect_range_async(
            RangeList ranges)
        {
            using values_type = std::vector<Value>;

            if (ranges.empty())
            {
                return hpx::make_ready_future(values_type{});
            }

            return hpx::async([ranges = HPX_MOVE(
                                   ranges)]() mutable -> values_type {
                return range_collector<ExPolicy,
                    is_seq>::template collect_range<Value>(HPX_MOVE(ranges));
            });
        }

        // Collect and execute one byte-bounded group of output chunks.
        //
        // Input ranges are flattened so collection can coalesce requests by
        // source locality within this group. The two captured input vectors
        // remain alive until all chunk operations in the group complete.
        //
        // Sequenced execution collects and processes the inputs directly.
        // Parallel execution starts both input collections independently.
        // Task policies use continuations instead of blocking the caller.

        static result_type getfrom_chunks(Algo const& algo, ExPolicy policy,
            chunk_list_type chunks, Args... args)
        {
            HPX_ASSERT(!chunks.empty());

            auto ranges1 = flatten_ranges<range_list1_type>(
                chunks, [](auto& chunk) -> auto& { return chunk.ranges1; });
            auto ranges2 = flatten_ranges<range_list2_type>(
                chunks, [](auto& chunk) -> auto& { return chunk.ranges2; });

            if constexpr (is_seq::value)
            {
                auto shared1 = std::make_shared<values_type1>(
                    range_collector<ExPolicy, is_seq>::template collect_range<
                        Value1>(HPX_MOVE(ranges1)));
                auto shared2 = std::make_shared<values_type2>(
                    range_collector<ExPolicy, is_seq>::template collect_range<
                        Value2>(HPX_MOVE(ranges2)));

                return invoke_chunks(algo, HPX_MOVE(policy), HPX_MOVE(chunks),
                    HPX_MOVE(shared1), HPX_MOVE(shared2), HPX_MOVE(args)...);
            }
            else
            {
                auto values1_f = collect_range_async<Value1>(HPX_MOVE(ranges1));

                hpx::future<values_type2> values2_f;

                try
                {
                    values2_f = collect_range_async<Value2>(HPX_MOVE(ranges2));
                }
                catch (...)
                {
                    // Do not leave the first collection running if launching the
                    // second collection fails.
                    values1_f.wait();
                    throw;
                }

                static constexpr bool is_task_policy =
                    hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>;

                if constexpr (is_task_policy)
                {
                    return hpx::dataflow(
                        [algorithm = algo, policy = HPX_MOVE(policy),
                            chunks = HPX_MOVE(chunks),
                            ... stored_args = HPX_MOVE(args)](
                            hpx::future<values_type1> ready1,
                            hpx::future<values_type2> ready2) mutable
                            -> result_type {
                            auto collected = get_capture_results<ExPolicy>(
                                HPX_MOVE(ready1), HPX_MOVE(ready2));

                            auto shared1 = std::make_shared<values_type1>(
                                HPX_MOVE(collected.first));
                            auto shared2 = std::make_shared<values_type2>(
                                HPX_MOVE(collected.second));

                            return invoke_chunks(algorithm, HPX_MOVE(policy),
                                HPX_MOVE(chunks), HPX_MOVE(shared1),
                                HPX_MOVE(shared2), HPX_MOVE(stored_args)...);
                        },
                        HPX_MOVE(values1_f), HPX_MOVE(values2_f));
                }
                else
                {
                    auto collected = get_capture_results<ExPolicy>(
                        HPX_MOVE(values1_f), HPX_MOVE(values2_f));

                    auto shared1 = std::make_shared<values_type1>(
                        HPX_MOVE(collected.first));
                    auto shared2 = std::make_shared<values_type2>(
                        HPX_MOVE(collected.second));

                    return invoke_chunks(algo, HPX_MOVE(policy),
                        HPX_MOVE(chunks), HPX_MOVE(shared1), HPX_MOVE(shared2),
                        HPX_MOVE(args)...);
                }
            }
        }

        // Process all chunks assigned to one destination locality.
        //
        // Chunk descriptions are divided by estimated input bytes. Groups are
        // processed sequentially so one group's captured buffers are released
        // before collection of the next group begins. Parallel policies still
        // execute the independent chunks inside each group concurrently.
        static result_type getfrom_batch(Algo const& algo, ExPolicy policy,
            chunk_list_type chunks, Args... args)
        {
            HPX_ASSERT(!chunks.empty());

            std::size_t const result_count = chunks.size();

            auto batches = make_byte_batches(HPX_MOVE(chunks));

            if (batches.size() == 1)
            {
                return getfrom_chunks(algo, HPX_MOVE(policy),
                    HPX_MOVE(batches.front()), HPX_MOVE(args)...);
            }

            constexpr bool is_task_policy =
                hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>;

            if constexpr (!is_task_policy)
            {
                batch_result_type results;
                results.reserve(result_count);

                for (auto& batch : batches)
                {
                    auto current =
                        getfrom_chunks(algo, policy, HPX_MOVE(batch), args...);

                    results.insert(results.end(),
                        std::make_move_iterator(current.begin()),
                        std::make_move_iterator(current.end()));
                }

                return results;
            }
            else
            {
                batch_result_type initial;
                initial.reserve(result_count);

                hpx::future<batch_result_type> operation =
                    hpx::make_ready_future(HPX_MOVE(initial));

                for (auto& batch : batches)
                {
                    operation = HPX_MOVE(operation).then(
                        [algorithm = algo, operation_policy = policy,
                            batch = HPX_MOVE(batch), ... operation_args = args](
                            hpx::future<batch_result_type> previous) mutable
                            -> hpx::future<batch_result_type> {
                            auto results = previous.get();

                            auto current = batch_receiver::getfrom_chunks(
                                algorithm, HPX_MOVE(operation_policy),
                                HPX_MOVE(batch), HPX_MOVE(operation_args)...);

                            return HPX_MOVE(current).then(
                                [results = HPX_MOVE(results)](
                                    hpx::future<batch_result_type>
                                        ready) mutable -> batch_result_type {
                                    auto current_results = ready.get();

                                    results.insert(results.end(),
                                        std::make_move_iterator(
                                            current_results.begin()),
                                        std::make_move_iterator(
                                            current_results.end()));

                                    return HPX_MOVE(results);
                                });
                        });
                }

                return operation;
            }
        }
    };

    HPX_CXX_EXPORT template <typename Value1, typename Value2, typename Chunk,
        typename Algo, typename R, typename ExPolicy, typename IsSeq,
        typename... Args>
    struct get_values_from_chunk_batch_action
      : hpx::actions::make_action<R (*)(Algo const&, ExPolicy,
                                      std::vector<Chunk>, Args...),
            &batch_receiver<Value1, Value2, Chunk, Algo, ExPolicy, IsSeq,
                Args...>::getfrom_batch,
            get_values_from_chunk_batch_action<Value1, Value2, Chunk, Algo, R,
                ExPolicy, IsSeq, Args...>>::type
    {
    };

    // Send one chunk batch to its destination locality.
    //
    // routing_partition_id identifies a destination partition used to route the
    // action. The action transports the algorithm object, execution policy,
    // chunk descriptions, comparator, and projections to that locality.
    //
    // The action result depends on ExPolicy and can therefore itself be a
    // future. handle_capture_exceptions flattens that result when necessary and
    // normalizes local and remote exceptions into the execution-policy-required
    // form.

    HPX_CXX_EXPORT template <typename Value1, typename Value2, typename Chunk,
        typename Algo, typename ExPolicy, typename IsSeq, typename... Args>
    HPX_FORCEINLINE
        hpx::future<std::vector<decltype(std::declval<Chunk>().dest)>>
        capture_dispatch_batch_async(hpx::id_type const& routing_partition_id,
            Algo&& algo, ExPolicy policy, IsSeq, std::vector<Chunk> chunks,
            Args&&... args)
    {
        HPX_ASSERT(!chunks.empty());

        using chunk_type = Chunk;
        using algo_type = std::decay_t<Algo>;

        using output_iterator = decltype(std::declval<chunk_type>().dest);

        using batch_result_type = std::vector<output_iterator>;

        using action_result_type =
            parallel::util::detail::algorithm_result_t<ExPolicy,
                batch_result_type>;

        get_values_from_chunk_batch_action<Value1, Value2, chunk_type,
            algo_type, action_result_type, ExPolicy, IsSeq,
            hpx::util::decay_unwrap_t<Args>...>
            act;

        hpx::future<batch_result_type> operation = hpx::async(act,
            hpx::colocated(routing_partition_id), HPX_FORWARD(Algo, algo),
            HPX_MOVE(policy), HPX_MOVE(chunks), HPX_FORWARD(Args, args)...);

        return handle_capture_exceptions<ExPolicy>(HPX_MOVE(operation));
    }
}    // namespace hpx::parallel::detail
