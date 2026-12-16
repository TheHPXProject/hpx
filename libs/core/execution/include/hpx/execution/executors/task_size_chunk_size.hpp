//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file task_size_chunk_size.hpp
/// \page hpx::execution::experimental::task_size_chunk_size
/// \headerfile hpx/execution.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/execution/detail/task_size_chunk_size_defaults.hpp>
#include <hpx/execution/executors/execution_parameters.hpp>
#include <hpx/execution/executors/get_chunking_costs.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/timing.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <chrono>
#include <limits>
#include <type_traits>
#include <utility>
#endif

namespace hpx::execution::experimental {

    ///////////////////////////////////////////////////////////////////////////
    /// Loop iterations are divided into chunks based on the task size of the
    /// loop body (see \a hpx::task_size). The run time a size stands for (see
    /// \a hpx::task_size_duration) is taken as the run time of one iteration,
    /// nothing is measured. The loop runs on as many cores as can be given
    /// \a chunks_per_core chunks of at least \a min_chunk_time each, at least
    /// on one, and then on the calling thread if it is only one chunk.
    ///
    /// A loop body without a size is chunked as with the default parameters.
    ///
    HPX_CXX_CORE_EXPORT struct task_size_chunk_size
    {
    public:
        /// Construct a \a task_size_chunk_size executor parameters object
        /// with the default minimal run time of a chunk and the default
        /// number of chunks per core.
        ///
        /// \note The defaults are 2.5 microseconds as the minimal run time of
        ///       a chunk and 8 chunks per core. They can be changed at startup
        ///       with the configuration entries
        ///       \a hpx.task_size_chunk_size.min_chunk_time_us (in
        ///       microseconds) and \a hpx.task_size_chunk_size.chunks_per_core.
        ///       The defaults are read when a loop is chunked, so an object
        ///       created before the runtime has started (for instance as part
        ///       of a global execution policy) uses the configured ones. An
        ///       executor can ask for a minimal run time of its own (see
        ///       \a hpx::execution::experimental::get_chunking_costs), which
        ///       replaces the default one for its loops.
        ///
        constexpr task_size_chunk_size() noexcept = default;

        /// Construct a \a task_size_chunk_size executor parameters object
        ///
        /// \param min_chunk_time  [in] The minimal run time of a chunk.
        /// \param chunks_per_core [in] The number of chunks each core should
        ///                        get for load balancing, 0 stands for the
        ///                        default number of chunks per core.
        ///
        explicit task_size_chunk_size(
            hpx::chrono::steady_duration const& min_chunk_time,
            std::size_t const chunks_per_core = 0) noexcept
          : min_chunk_time_(min_chunk_time.value())
          , chunks_per_core_(chunks_per_core)
        {
        }

        /// \cond NOINTERNAL
        // This executor parameters type takes the run time of one iteration
        // from the task size of the loop body.
        using uses_task_size = std::true_type;

        // The run time of one iteration as given by the loop body: from the
        // bytes it reads and writes if it gives them (the library's
        // operations on builtin elements) at the rate for the loop's whole
        // footprint (from the footprint of an iteration if it gives one, see
        // hpx::task_size_and_time::footprint, else from its bytes), else its
        // time if it gives one (see hpx::timed_task), else the time its size
        // stands for; f is not invoked. null_duration if none is known.
        template <typename Executor, typename F>
        hpx::chrono::steady_duration measure_iteration(
            Executor&&, F&& f, std::size_t const count) const
        {
            if (std::size_t const bytes =
                    hpx::traits::get_task_bytes<std::decay_t<F>>::call(f);
                bytes != 0 && count != 0)
            {
                // the time of an element: that of its bytes at the rate for
                // the loop's footprint, or for an iteration that calls a
                // function on them (a factor above zero) factor times the
                // larger of that and the minimal time of an iteration. The
                // rate is that of the cache the whole loop's data fits (or
                // of memory), whatever cores it runs on: a core's share of
                // the data is in its own caches only if it touched it last,
                // which the loop doesn't know. A loop that writes the
                // elements it reads touches fewer bytes than it moves (a
                // footprint below its bytes): its footprint picks the rate,
                // the one at which a core changes data in place, its bytes
                // give the time.
                float const factor =
                    hpx::traits::get_task_bytes_factor<std::decay_t<F>>::call(
                        f);
                std::size_t const footprint =
                    hpx::traits::get_task_footprint<std::decay_t<F>>::call(f);
                auto const floor = static_cast<hpx::chrono::picoseconds::rep>(
                    detail::get_min_iteration_time_ps());
                std::size_t const rate = footprint != 0 && footprint < bytes ?
                    detail::get_in_place_bytes_per_ns(count * footprint) :
                    detail::get_copy_bytes_per_ns(
                        count * (footprint != 0 ? footprint : bytes));
                auto const of_bytes =
                    static_cast<hpx::chrono::picoseconds::rep>(
                        (bytes * 1000 + rate) / (2 * rate));
                if (factor <= 0)
                {
                    return hpx::chrono::picoseconds(of_bytes);
                }
                return hpx::chrono::picoseconds(
                    static_cast<hpx::chrono::picoseconds::rep>(std::llround(
                        static_cast<double>(factor) *
                        static_cast<double>((std::max) (of_bytes, floor)))));
            }
            if (auto const time =
                    hpx::traits::get_task_time<std::decay_t<F>>::call(f);
                time.count() > 0)
            {
                return time;
            }
            auto const size =
                hpx::traits::get_task_size<std::decay_t<F>>::call(f);
            if (size == hpx::threads::task_size::unknown)
            {
                return hpx::chrono::null_duration;
            }
            return hpx::threads::task_size_duration(size);
        }

        // The cores of the table of the cores by work configured for the
        // executor, if there is one (see detail::get_cores_by_work). Else,
        // with a cost of a core: one core below where a second one pays,
        // else the square root of the loop's time on one core over that
        // cost, no more than can be given chunks_per_core chunks of at least
        // min_chunk_time each if those were given to this object. Without
        // one: as many cores as can be given that many chunks, at least one.
        // Not noexcept: the executor's processing_units_count throws if the
        // runtime isn't running.
        template <typename Executor>
        std::size_t processing_units_count(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const count) const
        {
            if (!iteration_duration)
            {
                return hpx::execution::experimental::processing_units_count(
                    exec, iteration_duration, count);
            }
            // in picoseconds: an iteration may run for less than a
            // nanosecond
            auto const per_iteration = iteration_duration.as_picoseconds();
            double const work = work_of(iteration_duration, count);

            // what more than one core costs on this executor; a loop too
            // short for a second core runs on the calling thread, without
            // asking the executor for its cores
            auto const costs =
                hpx::execution::experimental::get_chunking_costs(exec);

            // with a table of the cores by work configured for the
            // executor: its cores, in place of those computed from the costs
            if (std::size_t const cores =
                    detail::get_cores_by_work(costs, work);
                cores != 0)
            {
                if (cores == 1)
                {
                    return 1;
                }
                return std::clamp(cores, std::size_t(1),
                    hpx::execution::experimental::processing_units_count(
                        exec, iteration_duration, count));
            }

            if (work < single_core_work(costs))
            {
                return 1;
            }

            std::size_t const available_pus =
                hpx::execution::experimental::processing_units_count(
                    exec, iteration_duration, count);

            // with a cost per core: the cores that make the loop shortest if
            // each costs that much, the square root of the loop's time on
            // one core over the cost
            std::size_t const max_cores =
                (std::max) (available_pus, std::size_t(1));
            double const core_cost =
                static_cast<double>(costs.core_cost.count()) * 1000.0;
            // the cores that can be given chunks_per_core chunks of at least
            // min_chunk_time each (the iterations one core needs, computed
            // without multiplying by count, which could overflow)
            auto const chunked_cores = [&]() {
                auto const [min_chunk_time, chunks_per_core] =
                    get_values(costs.min_chunk_time);
                std::size_t const iterations_per_core =
                    scaled_quotient(to_picoseconds(min_chunk_time).count(),
                        static_cast<ps_rep>(chunks_per_core),
                        per_iteration.count());
                std::size_t const cores = iterations_per_core == 0 ?
                    count :
                    count / iterations_per_core;
                return std::clamp(cores, std::size_t(1), max_cores);
            };

            if (core_cost > 0.0)
            {
                double const root = std::sqrt(work / core_cost);
                std::size_t const cores =
                    root >= static_cast<double>(max_cores) ?
                    max_cores :
                    (std::max) (static_cast<std::size_t>(root), std::size_t(1));

                // a minimal run time of a chunk or a number of chunks per
                // core given to this object caps them: no more cores than
                // can be given that many chunks of that length, else some
                // would get no chunk (the defaults don't, they'd undo the
                // costs)
                return has_own_values() ? (std::min) (cores, chunked_cores()) :
                                          cores;
            }

            return chunked_cores();
        }

        // Whether processing_units_count returns 1 for a loop of count
        // iterations of the given run time on the executor (see
        // hpx::execution::experimental::runs_on_one_core): the executor's
        // table of the cores by work gives the loop one core, or, without a
        // table, the loop is too short for a second core with the executor's
        // costs. For an executor whose costs are configured ones (see
        // has_configured_chunking_costs_v) that is told without asking it for
        // them, from the smallest costs it may get: with the smallest cost of
        // a core if it may get one, and without a cost of a core if it may
        // get none (without a minimal run time of a chunk and a number of
        // chunks per core of its own, a time computed with the costs), and
        // below the smallest work from which a table may give it more than
        // one core. Other executors are asked for their costs
        // (get_chunking_costs, the defaults for an executor that has none of
        // its own).
        template <typename Executor>
        bool runs_on_one_core(Executor const& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const count) const noexcept
        {
            if (!iteration_duration)
            {
                return false;
            }
            double const work = work_of(iteration_duration, count);

            if constexpr (detail::has_configured_chunking_costs_v<Executor>)
            {
                auto const bounds = detail::get_chunking_cost_bounds(exec);

                // a table of the cores by work may give it more than one
                // core
                if (!(work < bounds.cores_by_work_from))
                {
                    return false;
                }
                if (min_chunk_time_ < duration::zero() && chunks_per_core_ == 0)
                {
                    return work < bounds.single_core_work;
                }

                // too short for chunks_per_core chunks of the minimal run
                // time to reach a second core, with the smallest minimal run
                // time the executor may have where none was given (see
                // processing_units_count, which caps the cores by them)
                if (work < chunked_single_core_work(bounds.min_chunk_time))
                {
                    return true;
                }

                if (bounds.core_cost.count() > 0 &&
                    !(work < single_core_work({bounds.min_chunk_time,
                                 bounds.core_cost, bounds.start_cost,
                                 std::chrono::nanoseconds(0)})))
                {
                    return false;
                }
                return !bounds.without_core_cost ||
                    work < single_core_work({bounds.min_chunk_time,
                               std::chrono::nanoseconds(0), bounds.start_cost,
                               std::chrono::nanoseconds(0)});
            }
            else
            {
                // the first tests of processing_units_count, and its cap
                auto const costs =
                    hpx::execution::experimental::get_chunking_costs(exec);
                if (std::size_t const cores =
                        detail::get_cores_by_work(costs, work);
                    cores != 0)
                {
                    return cores == 1;
                }
                return work < single_core_work(costs) ||
                    (has_own_values() &&
                        work < chunked_single_core_work(costs.min_chunk_time));
            }
        }

        // chunks_per_core chunks per core, none shorter than min_chunk_time.
        template <typename Executor>
        std::size_t get_chunk_size(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const cores, std::size_t const count) const noexcept
        {
            if (!iteration_duration || count == 0)
            {
                return 0;    // use the default
            }
            auto const per_iteration = iteration_duration.as_picoseconds();

            // a single core runs the whole loop as one chunk, on the calling
            // thread
            if (cores <= 1)
            {
                return count;
            }

            auto const [min_chunk_time, chunks_per_core] = get_values(exec);
            std::size_t const num_chunks =
                chunks_per_core * (std::max) (cores, std::size_t(1));
            std::size_t const balanced = (count + num_chunks - 1) / num_chunks;

            // iterations that run for at least min_chunk_time, rounding up
            // (without adding to the times, which can be the largest number
            // of picoseconds)
            auto const min_time = to_picoseconds(min_chunk_time);
            auto const min_iterations =
                static_cast<std::size_t>(min_time / per_iteration) +
                (min_time % per_iteration != hpx::chrono::picoseconds(0) ? 1 :
                                                                           0);

            return (std::min) (count, (std::max) (balanced, min_iterations));
        }
        /// \endcond

    private:
        /// \cond NOINTERNAL
        // the loop's time on one core in picoseconds (in double, which
        // doesn't overflow): an iteration may run for less than a nanosecond
        static constexpr double work_of(
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const count) noexcept
        {
            return static_cast<double>(
                       iteration_duration.as_picoseconds().count()) *
                static_cast<double>(count);
        }

        // whether a minimal run time of a chunk or a number of chunks per
        // core was given to this object
        constexpr bool has_own_values() const noexcept
        {
            return min_chunk_time_ >= duration::zero() || chunks_per_core_ != 0;
        }

        // The run time of a loop on one core below which chunks_per_core
        // chunks of the minimal run time don't fill a second core (with the
        // given minimal run time of the executor where none was given to
        // this object): one core then gets all of them.
        double chunked_single_core_work(
            std::chrono::nanoseconds const executor_min_chunk_time)
            const noexcept
        {
            auto const [min_chunk_time, chunks_per_core] =
                get_values(executor_min_chunk_time);
            return static_cast<double>(to_picoseconds(min_chunk_time).count()) *
                static_cast<double>(chunks_per_core);
        }

        // The time of a loop on one core in picoseconds below which it runs
        // on one core with the given costs (see processing_units_count): the
        // start cost, and what a second core needs, with a cost of a core 4
        // times that (fewer than two cores, the square root of the time over
        // the cost), else chunks_per_core chunks of the minimal run time (a
        // single core's iterations).
        double single_core_work(chunking_costs const& costs) const noexcept
        {
            double const start_cost =
                static_cast<double>(costs.start_cost.count()) * 1000.0;
            if (costs.core_cost.count() > 0)
            {
                return (std::max) (start_cost,
                    4.0 * static_cast<double>(costs.core_cost.count()) *
                        1000.0);
            }
            auto const [min_chunk_time, chunks_per_core] =
                get_values(costs.min_chunk_time);
            return (std::max) (start_cost,
                static_cast<double>(to_picoseconds(min_chunk_time).count()) *
                    static_cast<double>(chunks_per_core));
        }

        using duration = hpx::chrono::steady_clock::duration;
        using rep = duration::rep;
        using ps_rep = hpx::chrono::picoseconds::rep;

        // the minimal run time of a chunk in picoseconds, saturated at the
        // largest number of them (about 106 days)
        static constexpr hpx::chrono::picoseconds to_picoseconds(
            duration const& time) noexcept
        {
            return hpx::chrono::steady_duration(time).as_picoseconds();
        }

        // total * factor / part, rounded down, for a total and a factor of at
        // least zero and a positive part, without forming total * factor,
        // which can exceed the range of picoseconds (a minimal chunk time of
        // hours and 1024 chunks per core); saturated at the largest
        // std::size_t
        static constexpr std::size_t scaled_quotient(
            ps_rep const total, ps_rep const factor, ps_rep const part) noexcept
        {
            constexpr ps_rep max = (std::numeric_limits<ps_rep>::max)();
            if (part <= 0)
            {
                return (std::numeric_limits<std::size_t>::max)();
            }
            ps_rep const quotient = total / part;
            ps_rep const remainder = total % part;
            if (factor != 0 && quotient > max / factor)
            {
                return (std::numeric_limits<std::size_t>::max)();
            }
            // remainder < part, so remainder * factor / part < factor
            ps_rep const extra = remainder <= max / (factor == 0 ? 1 : factor) ?
                remainder * factor / part :
                static_cast<ps_rep>(static_cast<long double>(remainder) *
                    static_cast<long double>(factor) /
                    static_cast<long double>(part));
            // the sum fits in 64 unsigned bits (quotient * factor and extra
            // are at most the largest ps_rep), but not always in ps_rep
            std::uint64_t const result =
                static_cast<std::uint64_t>(quotient * factor) +
                static_cast<std::uint64_t>(extra);
            if constexpr (sizeof(std::size_t) < sizeof(std::uint64_t))
            {
                if (result > (std::numeric_limits<std::size_t>::max)())
                {
                    return (std::numeric_limits<std::size_t>::max)();
                }
            }
            return static_cast<std::size_t>(result);
        }

        // The minimal run time of a chunk and the number of chunks per core,
        // for the ones that were not given the executor's minimal run time
        // (the current default unless it asks for another one, see
        // get_chunking_costs) and the current default number of chunks per
        // core.
        template <typename Executor>
        std::pair<duration, std::size_t> get_values(
            Executor const& exec) const noexcept
        {
            if (min_chunk_time_ >= duration::zero() && chunks_per_core_ != 0)
            {
                return {min_chunk_time_, chunks_per_core_};
            }
            return get_values(
                hpx::execution::experimental::get_chunking_costs(exec)
                    .min_chunk_time);
        }

        // the same, with the executor's minimal run time of a chunk
        std::pair<duration, std::size_t> get_values(
            std::chrono::nanoseconds const executor_min_chunk_time)
            const noexcept
        {
            return {min_chunk_time_ >= duration::zero() ?
                    min_chunk_time_ :
                    hpx::chrono::steady_duration(executor_min_chunk_time)
                        .value(),
                chunks_per_core_ != 0 ?
                    chunks_per_core_ :
                    detail::get_task_size_chunk_size_defaults()
                        .chunks_per_core};
        }

        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const /* version */)
        {
            // clang-format off
            ar & min_chunk_time_ & chunks_per_core_;
            // clang-format on
        }
        /// \endcond

    private:
        /// \cond NOINTERNAL
        // a negative minimal run time and 0 chunks per core stand for the
        // defaults
        duration min_chunk_time_ = duration(-1);
        std::size_t chunks_per_core_ = 0;
        /// \endcond
    };

    /// \cond NOINTERNAL
    template <>
    struct is_executor_parameters<
        hpx::execution::experimental::task_size_chunk_size> : std::true_type
    {
    };
    /// \endcond
}    // namespace hpx::execution::experimental
