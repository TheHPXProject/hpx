//  Copyright (c) 2007-2024 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/pack_traversal.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/algorithms/detail/upper_lower_bound.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/foreach_partitioner.hpp>
#include <hpx/parallel/util/partitioner.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {
    /// \cond NOINTERNAL

    ///////////////////////////////////////////////////////////////////////////
    // The iterator refers to objects that stay where they are, it doesn't return
    // values or proxies.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    inline constexpr bool refers_to_objects_v =
        std::is_lvalue_reference_v<hpx::traits::iter_reference_t<Iter>> &&
        std::is_same_v<std::remove_cvref_t<hpx::traits::iter_reference_t<Iter>>,
            hpx::traits::iter_value_t<Iter>>;

    // The buffer keeps references to elements that are expensive to copy. Those
    // have to refer to the elements of the inputs themselves, and the
    // destination has to take them.
    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2,
        typename FwdIter>
    struct set_operations_buffer
    {
        template <typename T>
        class rewritable_ref
        {
        public:
            rewritable_ref() = default;

            explicit constexpr rewritable_ref(T const& item) noexcept
              : item_(&item)
            {
            }

            rewritable_ref& operator=(T const& item)
            {
                item_ = &item;
                return *this;
            }

            // different versions of clang-format produce different results
            // clang-format off
            operator T const&() const
            {
                HPX_ASSERT(item_ != nullptr);
                return *item_;
            }
            // clang-format on

        private:
            T const* item_ = nullptr;
        };

        using value_type = typename std::iterator_traits<FwdIter>::value_type;

        static constexpr bool keeps_references =
            !std::is_scalar_v<value_type> && refers_to_objects_v<Iter1> &&
            refers_to_objects_v<Iter2> && refers_to_objects_v<FwdIter> &&
            std::is_same_v<hpx::traits::iter_value_t<Iter1>, value_type> &&
            std::is_same_v<hpx::traits::iter_value_t<Iter2>, value_type>;

        using type = std::conditional_t<keeps_references,
            rewritable_ref<value_type>, value_type>;

        // Whether the operation may run twice instead of using a buffer. The
        // buffer stays for elements that own resources: those are expensive to
        // copy, and to compare as well.
        static constexpr bool may_run_twice =
            std::is_trivially_destructible_v<value_type>;
    };

    // The size of the largest cache a core uses, it may share it with others.
    HPX_CXX_CORE_EXPORT inline std::size_t last_level_cache_size()
    {
        static std::size_t const size = [] {
            auto const& topo = hpx::threads::create_topology();
            auto const mask = topo.get_thread_affinity_mask(0);
            std::size_t result = 0;
            for (int level = 1; level != 6; ++level)
            {
                result = (std::max) (result, topo.get_cache_size(mask, level));
            }
            return result;
        }();
        return size;
    }

    // An output iterator that only counts the elements written to it.
    HPX_CXX_CORE_EXPORT struct counting_output_iterator
    {
        struct ignore_element
        {
            template <typename T>
            constexpr ignore_element const& operator=(T&&) const noexcept
            {
                return *this;
            }
        };

        using iterator_category = std::output_iterator_tag;
        using value_type = void;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = ignore_element;

        constexpr ignore_element operator*() const noexcept
        {
            return {};
        }

        constexpr counting_output_iterator& operator++() noexcept
        {
            ++count;
            return *this;
        }

        constexpr counting_output_iterator operator++(int) noexcept
        {
            return {count++};
        }

        std::size_t count = 0;
    };

    // The elements one chunk of a set operation has produced.
    HPX_CXX_CORE_EXPORT struct set_chunk_data
    {
        // they are at the destination already
        static constexpr std::size_t in_place = static_cast<std::size_t>(-1);

        // (kept small, all cores search for theirs in the second step)
        std::size_t first = 0;     // the first iteration of the chunk
        std::size_t start = 0;     // where they are in the buffer; without one
                                   // the number of iterations of the chunk
        std::size_t len = 0;       // their number
        std::size_t target = 0;    // where they go in the destination
    };

    // The first step of the parallel set operations: run the operation for a
    // chunk of the input. An iteration is an element of one of the two inputs.
    // A chunk of them stands for its share of the first input and for the
    // elements of the second one that belong there.
    //
    // The chunks write their results to a buffer. Without one they only count
    // them, and the second step runs the operation again: writing to memory used
    // for the first time takes longer than that.
    //
    // The steps are named types: with the sender types in the names of lambdas,
    // the debug information of the scheduler executors' loops takes gigabytes.
    HPX_CXX_CORE_EXPORT template <typename Operation, typename Iter1,
        typename Iter2, typename Iter3, typename F, typename Proj1,
        typename Proj2>
    struct set_operation_chunk
    {
        using buffer_type =
            typename set_operations_buffer<Iter1, Iter2, Iter3>::type;
        static constexpr bool may_run_twice =
            set_operations_buffer<Iter1, Iter2, Iter3>::may_run_twice;
        using position = std::pair<std::size_t, std::size_t>;

        Iter1 first1;
        std::size_t len1;
        Iter2 first2;
        std::size_t len2;
        Iter3 dest;
        std::shared_ptr<buffer_type[]> buffer;    // may be empty
        HPX_NO_UNIQUE_ADDRESS F f;
        HPX_NO_UNIQUE_ADDRESS Proj1 proj1;
        HPX_NO_UNIQUE_ADDRESS Proj2 proj2;

        // Where a chunk starting with the given iteration begins in the two
        // inputs. Equal elements are never split, they all belong to the same
        // chunk.
        position split(std::size_t const iteration)
        {
            std::size_t const count = len1 + len2;
            if (iteration == count)
            {
                return {len1, len2};
            }

            // (scaled as floating point: the product of two sizes may not fit)
            std::size_t pos1 =
                static_cast<std::size_t>(static_cast<double>(iteration) *
                    (static_cast<double>(len1) / static_cast<double>(count)));
            if (pos1 == 0)
            {
                // (an empty first input: the last chunk does all of the work)
                return {0, 0};
            }
            if (pos1 >= len1)
            {
                return {len1, len2};
            }

            // Elements are compared where they are: a variable initialized from
            // one of them may hold a proxy, and assigning to it would change
            // the sequence.
            if (!HPX_INVOKE(f, HPX_INVOKE(proj1, first1[pos1 - 1]),
                    HPX_INVOKE(proj1, first1[pos1])))
            {
                // move back to the first one of the equal elements
                pos1 = detail::lower_bound(first1, first1 + (pos1 - 1),
                           HPX_INVOKE(proj1, first1[pos1]), f, proj1) -
                    first1;
                if (pos1 == 0)
                {
                    return {0, 0};
                }
            }

            std::size_t const pos2 =
                detail::lower_bound(first2, first2 + len2,
                    HPX_INVOKE(proj1, first1[pos1]), f, proj2) -
                first2;
            return {pos1, pos2};
        }

        set_chunk_data operator()(
            hpx::util::counting_iterator<std::size_t> const it,
            std::size_t const part_size)
        {
            if (part_size == len1 + len2)
            {
                // the only chunk needs no buffer
                Iter3 const last = Operation{}(first1, first1 + len1, first2,
                    first2 + len2, dest, f, proj1, proj2);
                return {0, set_chunk_data::in_place,
                    static_cast<std::size_t>(std::distance(dest, last))};
            }

            position const begin = split(*it);
            position const end = split(*it + part_size);
            if (begin == end)
            {
                return {};
            }

            if (!buffer)
            {
                return {*it, part_size,
                    run(begin, end, counting_output_iterator{}).count};
            }

            // the chunks before this one produce no more elements than fit
            // before start
            std::size_t const start =
                Operation::max_results(begin.first, begin.second);
            buffer_type* const out = buffer.get() + start;
            return {*it, start,
                static_cast<std::size_t>(run(begin, end, out) - out)};
        }

        // Runs the operation again for a chunk that has counted its results.
        void write_results(set_chunk_data const& data)
        {
            run(split(data.first), split(data.first + data.start),
                std::next(dest, data.target));
        }

    private:
        template <typename Out>
        Out run(position const& begin, position const& end, Out out)
        {
            return Operation{}(first1 + begin.first, first1 + end.first,
                first2 + begin.second, first2 + end.second, out, f, proj1,
                proj2);
        }
    };

    // Writes the results of the chunks that start with one of the iterations
    // [*it, *it + count) to the destination.
    HPX_CXX_CORE_EXPORT template <typename Chunk>
    struct write_set_results
    {
        // the chunks that have produced any elements, in order
        std::vector<set_chunk_data> const& results;
        Chunk const& chunk;

        void operator()(hpx::util::counting_iterator<std::size_t> const it,
            std::size_t const count, std::size_t = 0) const
        {
            auto const first_result = [this](std::size_t const iteration) {
                return std::lower_bound(results.begin(), results.end(),
                    iteration,
                    [](set_chunk_data const& data, std::size_t const i) {
                        return data.first < i;
                    });
            };
            auto const first_chunk = first_result(*it);
            auto const last_chunk = first_result(*it + count);

            if (chunk.buffer)
            {
                std::for_each(first_chunk, last_chunk,
                    [this](set_chunk_data const& data) {
                        auto const* const begin =
                            chunk.buffer.get() + data.start;
                        std::copy(begin, begin + data.len,
                            std::next(chunk.dest, data.target));
                    });
            }
            else if constexpr (Chunk::may_run_twice)
            {
                // (a copy, as the comparison may not be callable concurrently)
                std::for_each(first_chunk, last_chunk,
                    [operation = chunk](set_chunk_data const& data) mutable {
                        operation.write_results(data);
                    });
            }
        }
    };

    // The second step of the parallel set operations: write the results of the
    // chunks to the destination, on the executor of the first step and with its
    // parameters. It has the iterations of the first step and their size, so
    // that it is split the same way: the cores mostly write what they have
    // produced themselves, which is still in their caches.
    HPX_CXX_CORE_EXPORT template <typename Executor, typename Parameters,
        bool Parallel, typename Iter1, typename Iter2, typename Iter3,
        typename Chunk>
    struct set_operation_results
    {
        HPX_NO_UNIQUE_ADDRESS Executor exec;
        HPX_NO_UNIQUE_ADDRESS Parameters params;
        Chunk chunk;
        Iter1 last1;
        Iter2 last2;
        Iter3 dest;
        std::size_t count;
        hpx::threads::task_size_and_time size;

        template <typename Chunks>
        util::in_in_out_result<Iter1, Iter2, Iter3> operator()(
            Chunks&& chunks) const
        {
            std::vector<set_chunk_data> results;
            results.reserve(std::size(chunks));

            std::size_t total = 0;
            for (set_chunk_data const& data : chunks)
            {
                if (data.len != 0 && data.start != set_chunk_data::in_place)
                {
                    results.push_back(data);
                    results.back().target = total;
                }
                total += data.len;
            }

            if (!results.empty())
            {
                hpx::util::counting_iterator<std::size_t> const first(
                    std::size_t(0));
                write_set_results<Chunk> const write_results{results, chunk};

                if constexpr (Parallel)
                {
                    auto policy = hpx::execution::par.on(exec).with(params);
                    util::foreach_partitioner<decltype(policy)>::call(policy,
                        first, count,
                        hpx::threads::detail::with_task_size(
                            write_results, size),
                        [](auto last) { return last; });
                }
                else
                {
                    write_results(first, count);
                }
            }

            // The ranges overloads specify the returned input iterators as
            // last1 and last2, independently of where the operation stopped.
            return {last1, last2, std::next(dest, total)};
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Operation is the sequential operation: called with the two inputs, the
    // destination, the comparison and the projections it returns the end of its
    // output, and Operation::max_results returns the largest number of elements
    // it can produce from the given numbers of elements of the two inputs.
    HPX_CXX_CORE_EXPORT template <typename Operation, typename ExPolicy,
        typename Iter1, typename Sent1, typename Iter2, typename Sent2,
        typename Iter3, typename F, typename Proj1, typename Proj2>
    decltype(auto) set_operation(ExPolicy&& policy, Iter1 first1, Sent1 last1,
        Iter2 first2, Sent2 last2, Iter3 dest, F&& f, Proj1&& proj1,
        Proj2&& proj2)
    {
        using result_type = util::in_in_out_result<Iter1, Iter2, Iter3>;
        using buffer_traits = set_operations_buffer<Iter1, Iter2, Iter3>;
        using buffer_type = typename buffer_traits::type;

        // Scheduler-executor (S/R) policies copy sequentially: the parallel
        // path would instantiate index_queue_jobs_state whose D0/D1 destructors
        // are homed to libhpx_core and are missing for this policy, breaking
        // the link under clang -fvisibility=hidden. See #7344.
        constexpr bool copy_in_parallel =
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

        auto const len1 =
            static_cast<std::size_t>(detail::distance(first1, last1));
        auto const len2 =
            static_cast<std::size_t>(detail::distance(first2, last2));

        // an iteration has the size of the comparison of two elements
        auto const size =
            task_size_of_iteration<ExPolicy, task_size_argument_t<Iter1, Proj1>,
                task_size_argument_t<Iter2, Proj2>>(
                iteration_factors::set_operation, f, first1,
                detail::writes(dest));

        // The first use of a large buffer takes longer than running the
        // operation twice, unless the comparison is known to be expensive (see
        // hpx::large_task). For numbers a buffer that stays in the caches is the
        // fastest.
        std::size_t const max_results = Operation::max_results(len1, len2);
        bool const run_twice = copy_in_parallel &&
            buffer_traits::may_run_twice &&
            size.size <= hpx::threads::task_size::nano &&
            (!std::is_scalar_v<typename buffer_traits::value_type> ||
                max_results > last_level_cache_size() / sizeof(buffer_type));
        std::shared_ptr<buffer_type[]> buffer(
            run_twice ? nullptr : new buffer_type[max_results]);

        using executor_type = std::decay_t<decltype(policy.executor())>;
        using parameters_type = std::decay_t<decltype(policy.parameters())>;
        using chunk_type = set_operation_chunk<Operation, Iter1, Iter2, Iter3,
            std::decay_t<F>, std::decay_t<Proj1>, std::decay_t<Proj2>>;

        chunk_type f1{first1, len1, first2, len2, dest, HPX_MOVE(buffer),
            HPX_FORWARD(F, f), HPX_FORWARD(Proj1, proj1),
            HPX_FORWARD(Proj2, proj2)};
        set_operation_results<executor_type, parameters_type, copy_in_parallel,
            Iter1, Iter2, Iter3, chunk_type>
            f2{policy.executor(), policy.parameters(), f1,
                std::next(first1, len1), std::next(first2, len2), dest,
                len1 + len2, size};

        return util::partitioner<ExPolicy, result_type, set_chunk_data>::call(
            HPX_FORWARD(ExPolicy, policy),
            hpx::util::counting_iterator<std::size_t>(std::size_t(0)),
            len1 + len2,
            hpx::threads::detail::with_task_size(HPX_MOVE(f1), size),
            hpx::unwrapping(HPX_MOVE(f2)));
    }
    /// \endcond
}    // namespace hpx::parallel::detail
