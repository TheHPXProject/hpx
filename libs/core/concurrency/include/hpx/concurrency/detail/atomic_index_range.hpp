//  Copyright (c) 2020 Mikael Simberg
//  Copyright (c) 2022-2026 Hartmut Kaiser
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/datastructures.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <type_traits>
#include <utility>
#endif

namespace hpx::concurrency::detail {

    /// \brief Identify one of the ends of the queue
    HPX_CXX_CORE_EXPORT enum class queue_end : std::uint8_t {
        left = 0,
        right = 1
    };

    HPX_CXX_CORE_EXPORT template <queue_end Which>
    struct opposite_end;

    template <>
    struct opposite_end<queue_end::left>
    {
        static constexpr queue_end value = queue_end::right;
    };

    template <>
    struct opposite_end<queue_end::right>
    {
        static constexpr queue_end value = queue_end::left;
    };

    HPX_CXX_CORE_EXPORT template <queue_end Which>
    inline constexpr queue_end opposite_end_v = opposite_end<Which>::value;

    /// \brief A range of integers that threads take items from concurrently.
    ///
    /// The range [first, last) is held in one atomic word. Items can be taken
    /// from both ends: taking from the left returns first and advances it,
    /// taking from the right moves last back and returns it. A step larger
    /// than one takes every step-th item; the length of the range must then
    /// be a multiple of the step. The range has no padding of its own, so
    /// that many of them can be kept in an array; the index queues hold one
    /// padded to a cache line.
    HPX_CXX_CORE_EXPORT template <typename T = std::uint32_t>
    class atomic_index_range
    {
        static_assert(sizeof(T) <= 4,    //-V112
            "atomic_index_range assumes at most 32 bit indices to fit two "
            "indices in an at most 64 bit struct");
        static_assert(std::is_integral_v<T>,
            "atomic_index_range only works with integral indices");

        struct range
        {
            T first = 0;
            T last = 0;

            range() = default;

            constexpr range(T first, T last) noexcept
              : first(first)
              , last(last)
            {
            }

            constexpr bool empty() const noexcept
            {
                return first >= last;
            }

            // whether there is more than one item, without overflow
            constexpr bool has_several() const noexcept
            {
                return !empty() && last - 1 != first;
            }

            // The number of items a chunked pop takes from a non-empty range:
            // the given fraction of the items, at least one. (Computed in 64
            // bits: the length of a range of 32 bit indices may not fit
            // into T, a range of all values of std::int32_t for instance.)
            constexpr std::int64_t chunk_size(T const divisor) const noexcept
            {
                std::int64_t const count =
                    (static_cast<std::int64_t>(last) -
                        static_cast<std::int64_t>(first)) /
                    static_cast<std::int64_t>(divisor);
                return count == 0 ? 1 : count;
            }

            // first moved forward by the count of a chunk
            constexpr T first_after(std::int64_t const count) const noexcept
            {
                return static_cast<T>(static_cast<std::int64_t>(first) + count);
            }

            // last moved back by the count of a chunk
            constexpr T last_before(std::int64_t const count) const noexcept
            {
                return static_cast<T>(static_cast<std::int64_t>(last) - count);
            }
        };

    public:
        /// \brief Construct an empty range.
        constexpr atomic_index_range() noexcept = default;

        /// \brief Construct the range [first, last).
        constexpr atomic_index_range(T first, T last) noexcept
          : current_range(range{first, last})
        {
            HPX_ASSERT(first <= last);
        }

        /// \brief Copy-construct a range.
        ///
        /// No additional synchronization is done to ensure that other threads
        /// are not taking items from the range being copied. It is the
        /// caller's responsibility to ensure that it is safe to copy it.
        atomic_index_range(atomic_index_range const& other) noexcept
          : current_range(other.current_range.load(std::memory_order_relaxed))
        {
        }

        /// \brief Copy-assign a range.
        ///
        /// No additional synchronization is done to ensure that other threads
        /// are not taking items from either range. It is the caller's
        /// responsibility to ensure that it is safe to copy it.
        atomic_index_range& operator=(atomic_index_range const& other) noexcept
        {
            current_range.store(
                other.current_range.load(std::memory_order_relaxed),
                std::memory_order_relaxed);
            return *this;
        }

        /// \brief Reset the range to [first, last).
        ///
        /// No additional synchronization is done to ensure that other threads
        /// are not taking items from the range. It is the caller's
        /// responsibility to ensure that it is safe to reset it.
        void reset(T first, T last) noexcept
        {
            HPX_ASSERT(first <= last);
            current_range.store(range{first, last}, std::memory_order_relaxed);
        }

        /// \brief Attempt to take an item from the left of the range.
        ///
        /// \param step The distance to the next item, larger than zero.
        /// \returns The first item of the range, or hpx::nullopt if the range
        ///          is empty.
        hpx::optional<T> pop_left(T const step = 1) noexcept
        {
            HPX_ASSERT(step > 0);

            range expected_range =
                current_range.load(std::memory_order_relaxed);

            while (true)
            {
                if (expected_range.empty())
                {
                    return hpx::optional<T>(hpx::nullopt);
                }

                range const desired_range{
                    static_cast<T>(expected_range.first + step),
                    expected_range.last};

                if (current_range.compare_exchange_weak(
                        expected_range, desired_range))
                {
                    return hpx::optional<T>(expected_range.first);
                }

                // reduce pipeline pressure before retrying
                HPX_SMT_PAUSE;
            }
        }

        /// \brief Attempt to take an item from the right of the range.
        ///
        /// \param step The distance to the next item, larger than zero.
        /// \returns The last item of the range, or hpx::nullopt if the range
        ///          is empty.
        hpx::optional<T> pop_right(T const step = 1) noexcept
        {
            HPX_ASSERT(step > 0);

            range expected_range =
                current_range.load(std::memory_order_relaxed);

            while (true)
            {
                if (expected_range.empty())
                {
                    return hpx::optional<T>(hpx::nullopt);
                }

                range const desired_range{expected_range.first,
                    static_cast<T>(expected_range.last - step)};

                if (current_range.compare_exchange_weak(
                        expected_range, desired_range))
                {
                    return hpx::optional<T>(desired_range.last);
                }

                // reduce pipeline pressure before retrying
                HPX_SMT_PAUSE;
            }
        }

        /// \brief Attempt to take a range of items from the left.
        ///
        /// Take a range of items from the left (beginning) with a single
        /// atomic operation. It holds n / divisor items, but at least one,
        /// where n is the number of items left when it is taken.
        ///
        /// \param divisor The fraction of the items to take, larger than zero.
        /// \returns The range taken, [first, last), or hpx::nullopt if the
        ///          range is empty.
        hpx::optional<std::pair<T, T>> pop_left_chunk(T const divisor) noexcept
        {
            bool emptied = false;
            return pop_left_chunk(divisor, emptied);
        }

        /// \brief Attempt to take a range of items from the left, and tell
        ///        whether they were the last ones.
        ///
        /// As pop_left_chunk(divisor); emptied is set to whether the range
        /// is empty after the items were taken. Exactly one successful call
        /// takes the last items, so a range is counted as emptied once.
        ///
        /// \param divisor The fraction of the items to take, larger than zero.
        /// \param emptied Set if the call took the last items (unchanged if
        ///        it took none).
        /// \returns The range taken, [first, last), or hpx::nullopt if the
        ///          range is empty.
        hpx::optional<std::pair<T, T>> pop_left_chunk(
            T const divisor, bool& emptied) noexcept
        {
            HPX_ASSERT(divisor > 0);

            range expected_range =
                current_range.load(std::memory_order_relaxed);

            while (true)
            {
                if (expected_range.empty())
                {
                    return hpx::optional<std::pair<T, T>>(hpx::nullopt);
                }

                range const desired_range{
                    expected_range.first_after(
                        expected_range.chunk_size(divisor)),
                    expected_range.last};

                if (current_range.compare_exchange_weak(
                        expected_range, desired_range))
                {
                    emptied = desired_range.empty();
                    return hpx::optional<std::pair<T, T>>(std::pair<T, T>(
                        expected_range.first, desired_range.first));
                }

                // reduce pipeline pressure before retrying
                HPX_SMT_PAUSE;
            }
        }

        /// \brief Attempt to take a range of items from the right.
        ///
        /// Take a range of items from the right (end) with a single atomic
        /// operation. It holds n / divisor items, but at least one, where n
        /// is the number of items left when it is taken.
        ///
        /// \param divisor The fraction of the items to take, larger than zero.
        /// \returns The range taken, [first, last), or hpx::nullopt if the
        ///          range is empty.
        hpx::optional<std::pair<T, T>> pop_right_chunk(T const divisor) noexcept
        {
            bool emptied = false;
            return pop_right_chunk(divisor, emptied);
        }

        /// \brief Attempt to take a range of items from the right, and tell
        ///        whether they were the last ones.
        ///
        /// As pop_right_chunk(divisor); emptied is set to whether the range
        /// is empty after the items were taken. Exactly one successful call
        /// takes the last items, so a range is counted as emptied once.
        ///
        /// \param divisor The fraction of the items to take, larger than zero.
        /// \param emptied Set if the call took the last items (unchanged if
        ///        it took none).
        /// \returns The range taken, [first, last), or hpx::nullopt if the
        ///          range is empty.
        hpx::optional<std::pair<T, T>> pop_right_chunk(
            T const divisor, bool& emptied) noexcept
        {
            HPX_ASSERT(divisor > 0);

            range expected_range =
                current_range.load(std::memory_order_relaxed);

            while (true)
            {
                if (expected_range.empty())
                {
                    return hpx::optional<std::pair<T, T>>(hpx::nullopt);
                }

                range const desired_range{expected_range.first,
                    expected_range.last_before(
                        expected_range.chunk_size(divisor))};

                if (current_range.compare_exchange_weak(
                        expected_range, desired_range))
                {
                    emptied = desired_range.empty();
                    return hpx::optional<std::pair<T, T>>(std::pair<T, T>(
                        desired_range.last, expected_range.last));
                }

                // reduce pipeline pressure before retrying
                HPX_SMT_PAUSE;
            }
        }

        /// \brief Attempt to take an item from the given end of the range.
        ///
        /// \param step The distance to the next item, larger than zero.
        template <queue_end Which>
        hpx::optional<T> pop(T const step = 1) noexcept
        {
            if constexpr (Which == queue_end::left)
            {
                return pop_left(step);
            }
            else
            {
                return pop_right(step);
            }
        }

        bool empty() const noexcept
        {
            return current_range.load(std::memory_order_relaxed).empty();
        }

        // whether the range has more than one item left
        bool has_several() const noexcept
        {
            return current_range.load(std::memory_order_relaxed).has_several();
        }

        std::pair<T, T> get_current_range() const noexcept
        {
            range const r = current_range.load(std::memory_order_relaxed);
            return {r.first, r.last};
        }

    private:
        std::atomic<range> current_range;
    };
}    // namespace hpx::concurrency::detail
