//  Copyright (c) 2027 Harshit Saini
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
#include <hpx/modules/executors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <concepts>
#include <exception>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <numeric>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // segmented set_intersection
    //
    // 1. Cut both inputs at the same values, such that each piece has at most
    //    about one chunk of each of them. Equal elements are never separated.
    // 2. Intersect each piece on the locality that has most of its elements.
    //    The results stay there, only their number is returned.
    // 3. The numbers give the position of each result in the destination. Each
    //    locality sends its results directly to the owners of the destination.
    //
    // No elements go through the calling locality, except for the first one of
    // each chunk.

    /// \cond NOINTERNAL

    // The number of pieces a locality handles at the same time. This limits the
    // memory for the elements that are fetched from or sent to other
    // localities.
    HPX_CXX_EXPORT inline constexpr std::size_t set_intersection_window = 4;

    HPX_CXX_EXPORT template <typename LocalIterator>
    struct set_intersection_input
    {
        std::vector<partition_range<LocalIterator>> chunks;
        std::vector<std::size_t> offsets;    // of the first element of a chunk
        std::vector<hpx::id_type> localities;
        std::size_t size = 0;
    };

    // a part of both inputs that is intersected independently of the others
    HPX_CXX_EXPORT template <typename Local1, typename Local2>
    struct set_intersection_piece
    {
        std::vector<partition_range<Local1>> ranges1;
        std::vector<partition_range<Local2>> ranges2;
    };

    HPX_CXX_EXPORT template <typename Local>
    struct set_intersection_target
    {
        hpx::id_type partition_id;
        Local dest;
        std::size_t count;
    };

    // The results of one locality stay there until their positions are known.
    HPX_CXX_EXPORT struct set_intersection_kept
    {
        std::vector<std::size_t> counts;    // one for each piece
        std::uint64_t address;    // on the locality that has the results
    };

    ///////////////////////////////////////////////////////////////////////////
    // If there are as many operations as the policy allows at the same time,
    // waits until at least one of them has finished, and removes those.
    HPX_CXX_EXPORT template <typename ExPolicy,
        bool OneByOne = hpx::is_sequenced_execution_policy_v<ExPolicy>>
    void limit_set_intersection_window(
        std::vector<hpx::future<std::size_t>>& pending)
    {
        constexpr std::size_t limit = OneByOne ? 1 : set_intersection_window;
        if (pending.size() >= limit)
        {
            hpx::wait_any_nothrow(pending);

            // The operations that are still running have to stay in pending, also
            // if an allocation fails: they use data of the caller.
            auto const first_finished = std::partition(pending.begin(),
                pending.end(), [](auto const& f) { return !f.is_ready(); });
            std::vector<hpx::future<std::size_t>> finished(
                std::make_move_iterator(first_finished),
                std::make_move_iterator(pending.end()));
            pending.erase(first_finished, pending.end());
            get_capture_results<ExPolicy>(HPX_MOVE(finished));
        }
    }

    // Calls f(pending), which starts operations and stores them in pending, and
    // waits for all of them, also if f throws.
    HPX_CXX_EXPORT template <typename ExPolicy, typename F>
    void run_set_intersection_window(F&& f)
    {
        std::vector<hpx::future<std::size_t>> pending;
        pending.reserve(set_intersection_window);
        hpx::detail::try_catch_exception_ptr(
            [&] {
                f(pending);
                wait_for_started(pending);
                get_capture_results<ExPolicy>(std::exchange(pending, {}));
            },
            [&](std::exception_ptr ep) {
                wait_for_started(pending);
                std::rethrow_exception(HPX_MOVE(ep));
            });
    }

    ///////////////////////////////////////////////////////////////////////////
    // find, for each key, the first element of a range that isn't less
    HPX_CXX_EXPORT template <typename Local, typename Key, typename Comp,
        typename Proj, typename KeyProj>
    struct set_intersection_search
    {
        static std::vector<std::size_t> call(
            std::vector<partition_range<Local>> ranges, std::vector<Key> keys,
            Comp comp, Proj proj, KeyProj key_proj)
        {
            using traits = hpx::traits::segmented_local_iterator_traits<Local>;

            std::vector<std::size_t> positions;
            positions.reserve(ranges.size());
            for (std::size_t i = 0; i != ranges.size(); ++i)
            {
                auto const first = traits::local(ranges[i].first);
                auto const last = traits::local(ranges[i].last);
                auto&& key = keys[i];    // (may be a proxy)
                auto const position = detail::lower_bound(
                    first, last, HPX_INVOKE(key_proj, key), comp, proj);
                positions.push_back(
                    static_cast<std::size_t>(std::distance(first, position)));
            }
            return positions;
        }
    };

    HPX_CXX_EXPORT template <typename Local, typename Key, typename Comp,
        typename Proj, typename KeyProj>
    struct set_intersection_search_action
      : hpx::actions::make_action<std::vector<std::size_t> (*)(
                                      std::vector<partition_range<Local>>,
                                      std::vector<Key>, Comp, Proj, KeyProj),
            &set_intersection_search<Local, Key, Comp, Proj, KeyProj>::call,
            set_intersection_search_action<Local, Key, Comp, Proj,
                KeyProj>>::type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // the steps that run on the localities of the inputs
    HPX_CXX_EXPORT template <typename ExPolicy, typename Local1,
        typename Local2, typename Local3, typename Comp, typename Proj1,
        typename Proj2>
    struct set_intersection_worker
    {
        using value_type1 = typename std::iterator_traits<Local1>::value_type;
        using value_type2 = typename std::iterator_traits<Local2>::value_type;
        using piece_type = set_intersection_piece<Local1, Local2>;
        using target_type = set_intersection_target<Local3>;
        using values_type = std::vector<value_type1>;
        using results_type = std::vector<values_type>;

        static constexpr bool is_seq =
            hpx::is_sequenced_execution_policy_v<ExPolicy>;

        // Neighboring elements of a std::vector<bool> share their memory, so
        // that only one operation at a time can write to it.
        static constexpr bool seq_writes = is_seq ||
            std::is_same_v<typename std::iterator_traits<Local3>::value_type,
                bool>;

        // Calls f with the elements of the given ranges: in place if possible,
        // otherwise with a copy of them.
        template <typename Local, typename F>
        static decltype(auto) with_elements(
            std::vector<partition_range<Local>> const& ranges, F&& f)
        {
            using traits = hpx::traits::segmented_local_iterator_traits<Local>;
            using value_type = typename std::iterator_traits<Local>::value_type;

            if (ranges.size() == 1 &&
                get_partition_locality(ranges.front().partition_id) ==
                    hpx::find_here())
            {
                return f(traits::local(ranges.front().first),
                    traits::local(ranges.front().last));
            }

            std::vector<hpx::future<collected_partition_values<value_type>>>
                fetched;
            fetched.reserve(ranges.size());
            auto parts = hpx::detail::try_catch_exception_ptr(
                [&] {
                    for (auto const& range : ranges)
                    {
                        fetched.push_back(
                            capture_async<value_type>(range.partition_id,
                                std::vector<indexed_partition_range<Local>>{
                                    {0, range}}));
                    }
                    wait_for_started(fetched);
                    return get_capture_results<ExPolicy>(
                        std::exchange(fetched, {}));
                },
                [&](std::exception_ptr ep)
                    -> std::vector<collected_partition_values<value_type>> {
                    wait_for_started(fetched);
                    std::rethrow_exception(HPX_MOVE(ep));
                });

            std::vector<value_type> values = HPX_MOVE(parts.front().values);
            for (std::size_t i = 1; i != parts.size(); ++i)
            {
                values.insert(values.end(),
                    std::make_move_iterator(parts[i].values.begin()),
                    std::make_move_iterator(parts[i].values.end()));
                parts[i] = {};
            }
            return f(values.begin(), values.end());
        }

        static values_type intersect(ExPolicy const& policy,
            piece_type const& piece, Comp& comp, Proj1& proj1, Proj2& proj2)
        {
            return with_elements(piece.ranges1, [&](auto first1, auto last1) {
                return with_elements(
                    piece.ranges2, [&](auto first2, auto last2) {
                        values_type values;
                        // (a std::vector<bool> can't be written concurrently)
                        if constexpr (!is_seq &&
                            std::default_initializable<value_type1> &&
                            !std::is_same_v<value_type1, bool>)
                        {
                            values.resize(
                                (std::min) (static_cast<std::size_t>(
                                                std::distance(first1, last1)),
                                    static_cast<std::size_t>(
                                        std::distance(first2, last2))));

                            using result_type =
                                util::in_in_out_result<decltype(first1),
                                    decltype(first2),
                                    typename values_type::iterator>;
                            auto const result =
                                set_intersection<result_type>().call2(policy,
                                    std::false_type(), first1, last1, first2,
                                    last2, values.begin(), comp, proj1, proj2);
                            values.erase(result.out, values.end());
                        }
                        else
                        {
                            sequential_set_intersection(first1, last1, first2,
                                last2, std::back_inserter(values), comp, proj1,
                                proj2);
                        }
                        return values;
                    });
            });
        }

        // Intersects the given pieces and keeps the results on this locality:
        // the returned address owns them until it is passed to release.
        static set_intersection_kept compute(ExPolicy policy,
            std::vector<piece_type> pieces, Comp comp, Proj1 proj1, Proj2 proj2)
        {
            auto results = std::make_unique<results_type>(pieces.size());
            run_set_intersection_window<ExPolicy>([&](auto& pending) {
                for (std::size_t i = 0; i != pieces.size(); ++i)
                {
                    if constexpr (is_seq)
                    {
                        (*results)[i] =
                            intersect(policy, pieces[i], comp, proj1, proj2);
                    }
                    else
                    {
                        pending.push_back(
                            hpx::async([&, i, comp, proj1, proj2]() mutable {
                                (*results)[i] = intersect(
                                    policy, pieces[i], comp, proj1, proj2);
                                return (*results)[i].size();
                            }));
                        limit_set_intersection_window<ExPolicy>(pending);
                    }
                }
            });

            set_intersection_kept kept;
            kept.counts.reserve(results->size());
            for (auto const& values : *results)
                kept.counts.push_back(values.size());
            kept.address = reinterpret_cast<std::uint64_t>(results.release());
            return kept;
        }

        // Moves the kept results to the destination. They still have to be
        // released: the caller can't know whether a failed call has started.
        static std::size_t deliver(ExPolicy policy, std::uint64_t address,
            std::vector<std::vector<target_type>> targets)
        {
            auto& results = *reinterpret_cast<results_type*>(address);
            HPX_ASSERT(targets.size() == results.size());

            auto const write_policy = [&] {
                if constexpr (seq_writes && !is_seq)
                    return hpx::execution::seq;
                else
                    return policy;
            }();

            run_set_intersection_window<ExPolicy>([&](auto& pending) {
                auto const write = [&](target_type const& target,
                                       values_type&& part) {
                    pending.push_back(dispatch_async(target.partition_id,
                        captured_copy<Local1, Local3>(), write_policy,
                        std::bool_constant<seq_writes>(), HPX_MOVE(part),
                        target.dest));
                    limit_set_intersection_window<ExPolicy, seq_writes>(
                        pending);
                };

                for (std::size_t i = 0; i != targets.size(); ++i)
                {
                    values_type values = HPX_MOVE(results[i]);
                    if (targets[i].size() == 1)
                    {
                        HPX_ASSERT(targets[i].front().count == values.size());
                        write(targets[i].front(), HPX_MOVE(values));
                        continue;
                    }

                    auto next = std::make_move_iterator(values.begin());
                    for (auto const& target : targets[i])
                    {
                        auto const last = std::next(
                            next, static_cast<std::ptrdiff_t>(target.count));
                        write(target, values_type(next, last));
                        next = last;
                    }
                }
            });
            return 0;
        }

        static void release(std::uint64_t address)
        {
            std::unique_ptr<results_type> const results(
                reinterpret_cast<results_type*>(address));
        }
    };

    HPX_CXX_EXPORT template <typename Worker, typename ExPolicy, typename Comp,
        typename Proj1, typename Proj2>
    struct set_intersection_compute_action
      : hpx::actions::make_action<set_intersection_kept (*)(ExPolicy,
                                      std::vector<typename Worker::piece_type>,
                                      Comp, Proj1, Proj2),
            &Worker::compute,
            set_intersection_compute_action<Worker, ExPolicy, Comp, Proj1,
                Proj2>>::type
    {
    };

    HPX_CXX_EXPORT template <typename Worker, typename ExPolicy>
    struct set_intersection_deliver_action
      : hpx::actions::make_action<
            std::size_t (*)(ExPolicy, std::uint64_t,
                std::vector<std::vector<typename Worker::target_type>>),
            &Worker::deliver,
            set_intersection_deliver_action<Worker, ExPolicy>>::type
    {
    };

    HPX_CXX_EXPORT template <typename Worker>
    struct set_intersection_release_action
      : hpx::actions::make_action<void (*)(std::uint64_t), &Worker::release,
            set_intersection_release_action<Worker>>::type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // the steps that run on the calling locality
    HPX_CXX_EXPORT template <typename Iterator>
    auto make_set_intersection_input(
        Iterator first, Iterator last, std::size_t chunk_size)
    {
        using local_iterator = typename hpx::traits::segmented_iterator_traits<
            Iterator>::local_iterator;

        set_intersection_input<local_iterator> input;
        for (auto const& range : make_partition_ranges(first, last))
        {
            auto const locality = get_partition_locality(range.partition_id);
            auto size = static_cast<std::size_t>(
                std::distance(range.first, range.last));
            for (auto it = range.first; size != 0; /**/)
            {
                std::size_t const count = (std::min) (size, chunk_size);
                auto const next =
                    std::next(it, static_cast<std::ptrdiff_t>(count));
                input.chunks.push_back({range.partition_id, it, next});
                input.offsets.push_back(input.size);
                input.localities.push_back(locality);
                input.size += count;
                size -= count;
                it = next;
            }
        }
        return input;
    }

    // the chunks of each locality
    HPX_CXX_EXPORT inline std::map<hpx::id_type, std::vector<std::size_t>>
    group_set_intersection_chunks(std::vector<hpx::id_type> const& localities)
    {
        std::map<hpx::id_type, std::vector<std::size_t>> groups;
        for (std::size_t i = 0; i != localities.size(); ++i)
            groups[localities[i]].push_back(i);
        return groups;
    }

    // Starts one action for each group, waits for them (also if starting one of
    // them fails), and calls store for each group and its result.
    HPX_CXX_EXPORT template <typename ExPolicy, typename T, typename Groups,
        typename Start, typename Store>
    void for_each_set_intersection_group(
        Groups const& groups, Start&& start, Store&& store)
    {
        std::vector<hpx::future<T>> started;
        started.reserve(groups.size());
        hpx::detail::try_catch_exception_ptr(
            [&] {
                for (auto const& group : groups)
                {
                    started.push_back(start(group.second));
                    if constexpr (hpx::is_sequenced_execution_policy_v<
                                      ExPolicy>)
                    {
                        started.back().wait();
                    }
                }
            },
            [&](std::exception_ptr ep) {
                wait_for_started(started);
                std::rethrow_exception(HPX_MOVE(ep));
            });

        wait_for_started(started);
        auto results = get_capture_results<ExPolicy>(HPX_MOVE(started));
        auto result = results.begin();
        for (auto const& group : groups)
            store(group.second, *result++);
    }

    // the first element of each chunk
    HPX_CXX_EXPORT template <typename ExPolicy, typename Local>
    auto get_set_intersection_keys(set_intersection_input<Local> const& input)
    {
        using value_type = typename std::iterator_traits<Local>::value_type;
        using result_type = collected_partition_values<value_type>;
        using group_type = std::vector<std::size_t>;

        // (the elements may not be default constructible)
        std::vector<std::vector<value_type>> keys(input.chunks.size());
        for_each_set_intersection_group<ExPolicy, result_type>(
            group_set_intersection_chunks(input.localities),
            [&](group_type const& group) {
                std::vector<indexed_partition_range<Local>> ranges;
                ranges.reserve(group.size());
                for (std::size_t const i : group)
                {
                    auto const& chunk = input.chunks[i];
                    ranges.push_back({i,
                        {chunk.partition_id, chunk.first,
                            std::next(chunk.first)}});
                }
                return capture_async<value_type>(
                    input.chunks[group.front()].partition_id, HPX_MOVE(ranges));
            },
            [&](group_type const& group, result_type& result) {
                for (std::size_t i = 0; i != group.size(); ++i)
                    keys[group[i]].push_back(HPX_MOVE(result.values[i]));
            });

        std::vector<value_type> result;
        result.reserve(keys.size());
        for (auto& key : keys)
            result.push_back(HPX_MOVE(key.front()));
        return result;
    }

    // The position in the input of the first element that isn't less than the
    // key, for each of the keys. The first elements of the chunks tell which
    // chunk has it, so that one search on its owner is enough.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Local, typename Value,
        typename Key, typename Comp, typename Proj, typename KeyProj>
    void find_set_intersection_positions(
        set_intersection_input<Local> const& input,
        std::vector<Value>& chunk_keys, std::vector<Key>& keys, Comp& comp,
        Proj& proj, KeyProj& key_proj, std::vector<std::size_t>& positions)
    {
        using group_type = std::vector<std::pair<std::size_t, std::size_t>>;

        std::size_t const base = positions.size();
        positions.resize(base + keys.size(), 0);

        // pairs of a key and the chunk to search for it
        std::map<hpx::id_type, group_type> groups;
        for (std::size_t i = 0; i != keys.size(); ++i)
        {
            auto&& key = keys[i];    // (may be a proxy)
            auto const chunk =
                static_cast<std::size_t>(std::distance(chunk_keys.begin(),
                    detail::lower_bound(chunk_keys.begin(), chunk_keys.end(),
                        HPX_INVOKE(key_proj, key), comp, proj)));
            if (chunk != 0)
                groups[input.localities[chunk - 1]].emplace_back(i, chunk - 1);
        }

        for_each_set_intersection_group<ExPolicy, std::vector<std::size_t>>(
            groups,
            [&](group_type const& group) {
                std::vector<partition_range<Local>> ranges;
                std::vector<Key> group_keys;
                ranges.reserve(group.size());
                group_keys.reserve(group.size());
                for (auto const& [key, chunk] : group)
                {
                    ranges.push_back(input.chunks[chunk]);
                    group_keys.push_back(keys[key]);
                }
                auto const id = ranges.front().partition_id;
                return hpx::async(set_intersection_search_action<Local, Key,
                                      Comp, Proj, KeyProj>(),
                    hpx::colocated(id), HPX_MOVE(ranges), HPX_MOVE(group_keys),
                    comp, proj, key_proj);
            },
            [&](group_type const& group, std::vector<std::size_t>& found) {
                for (std::size_t i = 0; i != group.size(); ++i)
                {
                    positions[base + group[i].first] =
                        input.offsets[group[i].second] + found[i];
                }
            });
    }

    // the partition ranges of the elements [first, last) of an input
    HPX_CXX_EXPORT template <typename Local>
    std::vector<partition_range<Local>> get_set_intersection_ranges(
        set_intersection_input<Local> const& input, std::size_t first,
        std::size_t const last)
    {
        std::vector<partition_range<Local>> ranges;
        auto i =
            static_cast<std::size_t>(std::distance(input.offsets.begin(),
                                         std::upper_bound(input.offsets.begin(),
                                             input.offsets.end(), first)) -
                1);
        for (/**/; first != last; ++i)
        {
            auto const& chunk = input.chunks[i];
            std::size_t const end = (std::min) (last,
                i + 1 == input.offsets.size() ? input.size :
                                                input.offsets[i + 1]);
            auto const begin = std::next(chunk.first,
                static_cast<std::ptrdiff_t>(first - input.offsets[i]));
            auto const finish =
                std::next(begin, static_cast<std::ptrdiff_t>(end - first));

            if (!ranges.empty() &&
                ranges.back().partition_id == chunk.partition_id)
            {
                ranges.back().last = finish;
            }
            else
            {
                ranges.push_back({chunk.partition_id, begin, finish});
            }
            first = end;
        }
        return ranges;
    }

    // the locality with the largest part of the elements of a piece
    HPX_CXX_EXPORT template <typename Local1, typename Local2>
    hpx::id_type get_set_intersection_locality(
        set_intersection_piece<Local1, Local2> const& piece)
    {
        std::map<hpx::id_type, std::size_t> bytes;
        auto count = [&bytes](auto const& ranges, std::size_t const size) {
            for (auto const& range : ranges)
            {
                bytes[get_partition_locality(range.partition_id)] += size *
                    static_cast<std::size_t>(
                        std::distance(range.first, range.last));
            }
        };
        count(piece.ranges1,
            sizeof(typename std::iterator_traits<Local1>::value_type));
        count(piece.ranges2,
            sizeof(typename std::iterator_traits<Local2>::value_type));

        return std::max_element(bytes.begin(), bytes.end(),
            [](auto const& lhs, auto const& rhs) {
                return lhs.second < rhs.second;
            })
            ->first;
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp, typename Proj1, typename Proj2>
    Iter3 run_set_intersection(ExPolicy const& policy, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest, Comp& comp,
        Proj1& proj1, Proj2& proj2, std::size_t const chunk_size)
    {
        using local_iterator1 = typename hpx::traits::segmented_iterator_traits<
            Iter1>::local_iterator;
        using local_iterator2 = typename hpx::traits::segmented_iterator_traits<
            Iter2>::local_iterator;
        using traits3 = hpx::traits::segmented_iterator_traits<Iter3>;
        using local_iterator3 = typename traits3::local_iterator;

        using worker = set_intersection_worker<ExPolicy, local_iterator1,
            local_iterator2, local_iterator3, Comp, Proj1, Proj2>;
        using compute_action = set_intersection_compute_action<worker, ExPolicy,
            Comp, Proj1, Proj2>;
        using deliver_action =
            set_intersection_deliver_action<worker, ExPolicy>;
        using release_action = set_intersection_release_action<worker>;
        using targets_type =
            std::vector<std::vector<typename worker::target_type>>;

        if (first1 == last1 || first2 == last2)
            return dest;

        // 1. Each chunk starts a new piece. A cut is at the first one of the
        // elements equal to the first element of the chunk, in both inputs.
        auto const input1 =
            make_set_intersection_input(first1, last1, chunk_size);
        auto const input2 =
            make_set_intersection_input(first2, last2, chunk_size);
        auto keys1 = get_set_intersection_keys<ExPolicy>(input1);
        auto keys2 = get_set_intersection_keys<ExPolicy>(input2);

        std::vector<std::size_t> positions1;
        std::vector<std::size_t> positions2;
        find_set_intersection_positions<ExPolicy>(
            input1, keys1, keys1, comp, proj1, proj1, positions1);
        find_set_intersection_positions<ExPolicy>(
            input1, keys1, keys2, comp, proj1, proj2, positions1);
        find_set_intersection_positions<ExPolicy>(
            input2, keys2, keys1, comp, proj2, proj1, positions2);
        find_set_intersection_positions<ExPolicy>(
            input2, keys2, keys2, comp, proj2, proj2, positions2);

        std::vector<std::pair<std::size_t, std::size_t>> cuts;
        cuts.reserve(positions1.size() + 1);
        for (std::size_t i = 0; i != positions1.size(); ++i)
            cuts.emplace_back(positions1[i], positions2[i]);
        cuts.emplace_back(input1.size, input2.size);
        std::sort(cuts.begin(), cuts.end());

        // the pieces in the order of their elements, and those of each locality
        std::map<hpx::id_type, std::vector<std::size_t>> groups;
        std::vector<typename worker::piece_type> pieces;
        std::pair<std::size_t, std::size_t> previous(0, 0);
        for (auto cut : cuts)
        {
            // (this can't happen if the inputs are sorted)
            cut.second = (std::max) (cut.second, previous.second);
            if (cut.first != previous.first && cut.second != previous.second)
            {
                pieces.push_back({get_set_intersection_ranges(
                                      input1, previous.first, cut.first),
                    get_set_intersection_ranges(
                        input2, previous.second, cut.second)});
                groups[get_set_intersection_locality(pieces.back())].push_back(
                    pieces.size() - 1);
            }
            previous = cut;
        }

        // 2. intersect the pieces
        std::vector<hpx::future<set_intersection_kept>> computing;
        std::vector<set_intersection_kept> kept;
        std::vector<hpx::future<std::size_t>> delivering;
        computing.reserve(groups.size());
        kept.reserve(groups.size());
        delivering.reserve(groups.size());

        return hpx::detail::try_catch_exception_ptr(
            [&] {
                for (auto const& [locality, group] : groups)
                {
                    std::vector<typename worker::piece_type> local_pieces;
                    local_pieces.reserve(group.size());
                    for (std::size_t const i : group)
                        local_pieces.push_back(HPX_MOVE(pieces[i]));

                    computing.push_back(hpx::async(compute_action(), locality,
                        policy, HPX_MOVE(local_pieces), comp, proj1, proj2));
                    if constexpr (worker::is_seq)
                        computing.back().wait();
                }
                if (hpx::wait_all_nothrow(computing))
                {
                    std::list<std::exception_ptr> errors;
                    util::detail::handle_remote_exceptions<ExPolicy>::call(
                        computing, errors);
                }
                for (auto& f : computing)
                    kept.push_back(f.get());

                // 3. assign the results to the partitions of the destination
                std::vector<std::size_t> counts(pieces.size());
                std::size_t k = 0;
                for (auto const& group : groups)
                {
                    for (std::size_t i = 0; i != group.second.size(); ++i)
                        counts[group.second[i]] = kept[k].counts[i];
                    ++k;
                }

                std::size_t const total = std::accumulate(
                    counts.begin(), counts.end(), std::size_t(0));

                targets_type targets(pieces.size());
                if (total != 0)
                {
                    // (a destination without elements has no segments)
                    auto segment = traits3::segment(dest);
                    auto out = traits3::local(dest);
                    for (std::size_t i = 0; i != counts.size(); ++i)
                    {
                        while (counts[i] != 0)
                        {
                            while (out == traits3::end(segment))
                                out = traits3::begin(++segment);

                            std::size_t const count = (std::min) (counts[i],
                                static_cast<std::size_t>(
                                    std::distance(out, traits3::end(segment))));
                            targets[i].push_back(
                                {traits3::get_id(segment), out, count});
                            std::advance(
                                out, static_cast<std::ptrdiff_t>(count));
                            counts[i] -= count;
                        }
                    }
                }

                k = 0;
                for (auto const& [locality, group] : groups)
                {
                    targets_type local_targets;
                    local_targets.reserve(group.size());
                    for (std::size_t const i : group)
                        local_targets.push_back(HPX_MOVE(targets[i]));

                    delivering.push_back(hpx::async(deliver_action(), locality,
                        policy, kept[k++].address, HPX_MOVE(local_targets)));
                    if constexpr (worker::seq_writes)
                        delivering.back().wait();
                }
                wait_for_started(delivering);
                get_capture_results<ExPolicy>(std::exchange(delivering, {}));

                // the values are gone already, there is no need to wait
                k = 0;
                for (auto const& group : groups)
                {
                    (void) hpx::async(release_action(), group.first,
                        std::exchange(kept[k++].address, 0));
                }

                return std::next(dest, static_cast<std::ptrdiff_t>(total));
            },
            [&](std::exception_ptr ep) -> Iter3 {
                wait_for_started(computing);
                wait_for_started(delivering);

                // nothing uses the results anymore, release all of them
                std::vector<hpx::future<void>> releasing;
                auto release = [&](hpx::id_type const& locality,
                                   std::uint64_t const address) {
                    releasing.push_back(
                        hpx::async(release_action(), locality, address));
                };
                std::size_t k = 0;
                for (auto const& group : groups)
                {
                    if (k < kept.size())
                    {
                        if (kept[k].address != 0)
                            release(group.first, kept[k].address);
                    }
                    else if (k < computing.size() && computing[k].valid() &&
                        !computing[k].has_exception())
                    {
                        release(group.first, computing[k].get().address);
                    }
                    ++k;
                }
                (void) hpx::wait_all_nothrow(releasing);
                std::rethrow_exception(HPX_MOVE(ep));
            });
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp, typename Proj1, typename Proj2>
    util::detail::algorithm_result_t<ExPolicy,
        util::in_in_out_result<Iter1, Iter2, Iter3>>
    segmented_set_intersection(ExPolicy&& policy, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp, Proj1 proj1,
        Proj2 proj2,
        std::size_t const chunk_size = max_capture_batch_elements<
            std::iter_value_t<Iter1>, std::iter_value_t<Iter2>>())
    {
        using result_type = util::in_in_out_result<Iter1, Iter2, Iter3>;

        auto run = [=,
                       sync_policy = hpx::execution::experimental::to_non_task(
                           policy)]() mutable -> result_type {
            using policy_type = std::decay_t<decltype(sync_policy)>;
            return hpx::detail::try_catch_exception_ptr(
                [&]() -> result_type {
                    auto out = run_set_intersection(sync_policy, first1, last1,
                        first2, last2, dest, comp, proj1, proj2, chunk_size);
                    return {last1, last2, HPX_MOVE(out)};
                },
                [](std::exception_ptr ep) -> result_type {
                    if constexpr (hpx::is_unsequenced_execution_policy_v<
                                      policy_type>)
                    {
                        exception_list_termination_handler();
                    }
                    else
                    {
                        return handle_exception<policy_type, result_type>::call(
                            HPX_MOVE(ep));
                    }
                });
        };

        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
            return hpx::async(HPX_MOVE(run));
        else
            return run();
    }
    /// \endcond
}    // namespace hpx::parallel::detail

// The segmented iterators we support all live in namespace hpx::segmented
namespace hpx::segmented {

    namespace detail {

        template <typename Iter>
        concept segmented_set_intersection_iterator =
            hpx::segmented_iterator<Iter> && std::random_access_iterator<Iter>;

        template <typename ExPolicy>
        concept segmented_set_intersection_policy =
            hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;
    }    // namespace detail

    // The comparison and the projections are sent to the owners of the inputs.
    // Equal elements are handled together on one locality: inputs that mostly
    // consist of equal elements are not intersected in parallel.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp = hpx::parallel::detail::less>
        requires(detail::segmented_set_intersection_policy<ExPolicy> &&
            detail::segmented_set_intersection_iterator<Iter1> &&
            detail::segmented_set_intersection_iterator<Iter2> &&
            detail::segmented_set_intersection_iterator<Iter3>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, Iter3> hpx_invoke(
        hpx::set_intersection_t, ExPolicy&& policy, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp())
    {
        return hpx::parallel::util::get_third_element(
            hpx::parallel::detail::segmented_set_intersection(
                HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2,
                dest, HPX_MOVE(comp), hpx::identity_v, hpx::identity_v));
    }

    HPX_CXX_EXPORT template <typename Iter1, typename Iter2, typename Iter3,
        typename Comp = hpx::parallel::detail::less>
        requires(detail::segmented_set_intersection_iterator<Iter1> &&
            detail::segmented_set_intersection_iterator<Iter2> &&
            detail::segmented_set_intersection_iterator<Iter3>)
    Iter3 hpx_invoke(hpx::set_intersection_t, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp())
    {
        return hpx::parallel::util::get_third_element(
            hpx::parallel::detail::segmented_set_intersection(
                hpx::execution::seq, first1, last1, first2, last2, dest,
                HPX_MOVE(comp), hpx::identity_v, hpx::identity_v));
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp = hpx::ranges::less,
        typename Proj1 = hpx::identity, typename Proj2 = hpx::identity>
        requires(detail::segmented_set_intersection_policy<ExPolicy> &&
            detail::segmented_set_intersection_iterator<Iter1> &&
            detail::segmented_set_intersection_iterator<Iter2> &&
            detail::segmented_set_intersection_iterator<Iter3>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        hpx::ranges::set_intersection_result<Iter1, Iter2, Iter3>>
    hpx_invoke(hpx::ranges::set_intersection_t, ExPolicy&& policy, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp(),
        Proj1 proj1 = Proj1(), Proj2 proj2 = Proj2())
    {
        return hpx::parallel::detail::segmented_set_intersection(
            HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2, dest,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
    }

    HPX_CXX_EXPORT template <typename Iter1, typename Iter2, typename Iter3,
        typename Comp = hpx::ranges::less, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
        requires(detail::segmented_set_intersection_iterator<Iter1> &&
            detail::segmented_set_intersection_iterator<Iter2> &&
            detail::segmented_set_intersection_iterator<Iter3>)
    hpx::ranges::set_intersection_result<Iter1, Iter2, Iter3> hpx_invoke(
        hpx::ranges::set_intersection_t, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp(),
        Proj1 proj1 = Proj1(), Proj2 proj2 = Proj2())
    {
        return hpx::parallel::detail::segmented_set_intersection(
            hpx::execution::seq, first1, last1, first2, last2, dest,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
    }
}    // namespace hpx::segmented
