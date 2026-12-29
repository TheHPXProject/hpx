//  Copyright (c) 2020 Mikael Simberg
//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/assert.hpp>
#include <hpx/concurrency/cache_line_data.hpp>
#include <hpx/concurrency/detail/atomic_index_range.hpp>
#include <hpx/modules/datastructures.hpp>

#include <hpx/config.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <type_traits>
#include <utility>
#endif

namespace hpx::concurrency::detail {

    /// \brief A concurrent queue which can only hold contiguous ranges of
    ///        integers.
    ///
    /// A concurrent queue which can be initialized with a range of integers.
    /// Items can be popped from both ends of the queue. Popping from the right
    /// decrements the next element that will be popped from the right, if there
    /// are items left. Popping from the left increments the next element that
    /// will be popped from the left, if there are items left.
    ///
    /// The queue is an atomic_index_range padded to a cache line.
    HPX_CXX_CORE_EXPORT template <typename T = std::uint32_t>
    class contiguous_index_queue
    {
    public:
        /// \brief Reset the queue with the given range.
        ///
        /// Reset the queue with the given range. No additional synchronization
        /// is done to ensure that other threads are not accessing elements from
        /// the queue. It is the caller's responsibility to ensure that it is
        /// safe to reset the queue.
        ///
        /// \param first Beginning of the new range.
        /// \param last  End of the new range.
        constexpr void reset(T first, T last) noexcept
        {
            initial_range = {first, last};
            current_range.data_.reset(first, last);
        }

        /// \brief Construct a new contiguous_index_queue.
        ///
        /// Construct a new queue with an empty range.
        constexpr contiguous_index_queue() noexcept
          : initial_range{}
          , current_range{}
        {
        }

        /// \brief Construct a new contiguous_index_queue with the given range.
        ///
        /// Construct a new queue with the given range as the initial range.
        constexpr contiguous_index_queue(T first, T last) noexcept
          : initial_range{first, last}
          , current_range{first, last}
        {
        }

        /// \brief Copy-construct a queue.
        ///
        /// No additional synchronization is done to ensure that other threads
        /// are not accessing elements from the queue being copied. It is the
        /// caller's responsibility to ensure that it is safe to copy the queue.
        contiguous_index_queue(contiguous_index_queue const& other) noexcept
          : initial_range{other.initial_range}
          , current_range{other.current_range.data_}
        {
        }

        /// \brief Copy-assign a queue.
        ///
        /// No additional synchronization is done to ensure that other threads
        /// are not accessing elements from the queue being copied. It is the
        /// caller's responsibility to ensure that it is safe to copy the queue.
        contiguous_index_queue& operator=(
            contiguous_index_queue const& other) noexcept
        {
            initial_range = other.initial_range;
            current_range.data_ = other.current_range.data_;
            return *this;
        }

        /// \brief Attempt to pop an item from the left of the queue.
        ///
        /// Attempt to pop an item from the left (beginning) of the queue. If
        /// no items are left hpx::nullopt is returned.
        hpx::optional<T> pop_left() noexcept
        {
            return current_range.data_.pop_left();
        }

        /// \brief Attempt to pop an item from the right of the queue.
        ///
        /// Attempt to pop an item from the right (end) of the queue. If no
        /// items are left hpx::nullopt is returned.
        hpx::optional<T> pop_right() noexcept
        {
            return current_range.data_.pop_right();
        }

        /// \brief Attempt to pop a range of items from the left of the queue.
        ///
        /// Attempt to pop a range of items from the left (beginning) of the
        /// queue with a single atomic operation. The range holds n / divisor
        /// items, but at least one, where n is the number of items in the
        /// queue when the range is taken. If no items are left hpx::nullopt
        /// is returned.
        ///
        /// \param divisor The fraction of the items in the queue to pop, must
        ///        be larger than zero.
        /// \returns The popped range [first, last), or hpx::nullopt.
        hpx::optional<std::pair<T, T>> pop_left_chunk(T const divisor) noexcept
        {
            return current_range.data_.pop_left_chunk(divisor);
        }

        /// \brief Attempt to pop a range of items from the left of the
        ///        queue, and tell whether they were the last ones.
        ///
        /// As pop_left_chunk(divisor); emptied is set to whether the queue
        /// is empty after the items were taken (unchanged if none were).
        hpx::optional<std::pair<T, T>> pop_left_chunk(
            T const divisor, bool& emptied) noexcept
        {
            return current_range.data_.pop_left_chunk(divisor, emptied);
        }

        /// \brief Attempt to pop a range of items from the right of the queue.
        ///
        /// Attempt to pop a range of items from the right (end) of the queue
        /// with a single atomic operation. The range holds n / divisor items,
        /// but at least one, where n is the number of items in the queue when
        /// the range is taken. If no items are left hpx::nullopt is returned.
        ///
        /// \param divisor The fraction of the items in the queue to pop, must
        ///        be larger than zero.
        /// \returns The popped range [first, last), or hpx::nullopt.
        hpx::optional<std::pair<T, T>> pop_right_chunk(T const divisor) noexcept
        {
            return current_range.data_.pop_right_chunk(divisor);
        }

        /// \brief Attempt to pop a range of items from the right of the
        ///        queue, and tell whether they were the last ones.
        ///
        /// As pop_right_chunk(divisor); emptied is set to whether the queue
        /// is empty after the items were taken (unchanged if none were).
        hpx::optional<std::pair<T, T>> pop_right_chunk(
            T const divisor, bool& emptied) noexcept
        {
            return current_range.data_.pop_right_chunk(divisor, emptied);
        }

        /// \brief Attempt to pop an item from the given end of the queue.
        ///
        /// Attempt to pop an item from the given end of the queue. If no items
        /// are left hpx::nullopt is returned.
        template <queue_end Which>
        hpx::optional<T> pop() noexcept
        {
            return current_range.data_.template pop<Which>();
        }

        constexpr bool empty() const noexcept
        {
            return current_range.data_.empty();
        }

        std::pair<T, T> get_current_range() const noexcept
        {
            return current_range.data_.get_current_range();
        }

    private:
        std::pair<T, T> initial_range;
        hpx::util::cache_line_data<atomic_index_range<T>> current_range;
    };
}    // namespace hpx::concurrency::detail
