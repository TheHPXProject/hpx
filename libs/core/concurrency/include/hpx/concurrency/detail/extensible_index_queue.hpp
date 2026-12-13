//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/concurrency/cache_line_data.hpp>
#include <hpx/concurrency/detail/contiguous_index_queue.hpp>
#include <hpx/modules/datastructures.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <type_traits>
#endif

namespace hpx::concurrency::detail {

    /// \brief A concurrent queue of integers that its owner can extend.
    ///
    /// The queue holds the items at the positions [first, last) of a buffer
    /// of a fixed capacity, which the caller provides (see reset). Its owner
    /// pushes items to the right and pops them from the right (the item it
    /// pushed last first), any thread pops them from the left (the oldest
    /// item first), for instance to steal them.
    ///
    /// A position is claimed (with one atomic operation on the pair of
    /// positions) before its item is read. Once claimed from the left, a
    /// position is never written again: the owner only writes at last, which
    /// is not less than first. A push writes at last, which must be less
    /// than the capacity. A position popped from the right is written again
    /// by the next push; a position popped from the left is not reused until
    /// the next reset. So the capacity must be at least the number of items
    /// pushed after the last reset, less the number of those that were
    /// popped from the right before the push.
    HPX_CXX_CORE_EXPORT template <typename T = std::uint32_t>
    class extensible_index_queue
    {
        static_assert(std::is_integral_v<T>,
            "extensible_index_queue only works with integral items");

        // The positions first and last, packed into one 64 bit word (last in
        // the upper half) and unpacked with shifts and masks. (A struct of
        // two 32 bit members made MSVC 19.5x index the buffer with the whole
        // word: it took the lower half for already zero-extended.)
        using position_type = std::uint32_t;
        using pair_type = std::uint64_t;

        static constexpr pair_type make_pair(
            position_type first, position_type last) noexcept
        {
            return (static_cast<pair_type>(last) << 32) |
                static_cast<pair_type>(first);
        }

        static constexpr position_type first_of(pair_type pair) noexcept
        {
            return static_cast<position_type>(pair & 0xffff'ffffu);
        }

        static constexpr position_type last_of(pair_type pair) noexcept
        {
            return static_cast<position_type>(pair >> 32);
        }

        static constexpr bool empty(pair_type pair) noexcept
        {
            return first_of(pair) >= last_of(pair);
        }

    public:
        /// \brief Construct an empty queue without a buffer.
        constexpr extensible_index_queue() noexcept
          : items_(nullptr)
          , capacity_(0)
          , current_range{}
        {
        }

        /// \brief Construct an empty queue on the given buffer.
        ///
        /// \param buffer   The buffer for the items, capacity elements; the
        ///                 caller keeps it alive while the queue is used.
        /// \param capacity The number of pushes the queue has room for.
        constexpr extensible_index_queue(
            T* buffer, std::uint32_t capacity) noexcept
          : items_(nullptr)
          , capacity_(0)
          , current_range{}
        {
            reset(buffer, capacity);
        }

        /// \brief Copy-construct a queue.
        ///
        /// The copy uses the same buffer, but keeps its positions on its own.
        /// So once one of the two pushes an item, or pops one from the right
        /// (after which its next push writes that position again), the other
        /// one must not be used anymore: copying is meant to move a queue.
        /// No additional synchronization is done to ensure that other threads
        /// are not accessing the queue being copied. It is the caller's
        /// responsibility to ensure that it is safe to copy the queue.
        extensible_index_queue(extensible_index_queue const& other) noexcept
          : items_(other.items_)
          , capacity_(other.capacity_)
          , current_range{}
        {
            current_range.data_ =
                other.current_range.data_.load(std::memory_order_relaxed);
        }

        /// \brief Copy-assign a queue.
        ///
        /// The same rules apply as for the copy constructor.
        extensible_index_queue& operator=(
            extensible_index_queue const& other) noexcept
        {
            if (this != &other)
            {
                items_ = other.items_;
                capacity_ = other.capacity_;
                current_range.data_ =
                    other.current_range.data_.load(std::memory_order_relaxed);
            }
            return *this;
        }

        /// \brief Empty the queue and let it use the given buffer.
        ///
        /// No additional synchronization is done to ensure that other threads
        /// are not accessing the queue. It is the caller's responsibility to
        /// ensure that it is safe to reset the queue.
        ///
        /// \param buffer   The buffer for the items, capacity elements; the
        ///                 caller keeps it alive while the queue is used.
        /// \param capacity The number of pushes the queue has room for.
        constexpr void reset(T* buffer, std::uint32_t capacity) noexcept
        {
            HPX_ASSERT(buffer != nullptr || capacity == 0);
            items_ = buffer;
            capacity_ = capacity;
            current_range.data_ = make_pair(0, 0);
        }

        /// \brief Push an item to the right of the queue.
        ///
        /// Only the owner of the queue may push, and only one thread at a time.
        void push_right(T item) noexcept
        {
            pair_type expected =
                current_range.data_.load(std::memory_order_relaxed);

            // only the owner changes last: the position stays the same
            position_type const position = last_of(expected);
            HPX_ASSERT(position < capacity_);
            items_[position] = item;

            while (!current_range.data_.compare_exchange_weak(expected,
                make_pair(first_of(expected), position + 1),
                std::memory_order_release, std::memory_order_relaxed))
            {
            }
        }

        /// \brief Attempt to pop an item from the left of the queue.
        ///
        /// Attempt to pop the oldest item. Any thread may pop from the left.
        /// If no items are left hpx::nullopt is returned.
        hpx::optional<T> pop_left() noexcept
        {
            pair_type expected =
                current_range.data_.load(std::memory_order_relaxed);

            while (true)
            {
                if (empty(expected))
                {
                    return hpx::optional<T>(hpx::nullopt);
                }

                position_type const position = first_of(expected);
                if (current_range.data_.compare_exchange_weak(expected,
                        make_pair(position + 1, last_of(expected)),
                        std::memory_order_acquire, std::memory_order_relaxed))
                {
                    // the position is claimed: nobody writes it any more
                    return hpx::optional<T>(items_[position]);
                }

                // reduce pipeline pressure before retrying
                HPX_SMT_PAUSE;
            }
        }

        /// \brief Attempt to pop an item from the right of the queue.
        ///
        /// Attempt to pop the item pushed last. Only the owner of the queue
        /// may pop from the right. If no items are left hpx::nullopt is
        /// returned.
        hpx::optional<T> pop_right() noexcept
        {
            pair_type expected =
                current_range.data_.load(std::memory_order_relaxed);

            while (true)
            {
                if (empty(expected))
                {
                    return hpx::optional<T>(hpx::nullopt);
                }

                position_type const position = last_of(expected) - 1;
                if (current_range.data_.compare_exchange_weak(expected,
                        make_pair(first_of(expected), position),
                        std::memory_order_acquire, std::memory_order_relaxed))
                {
                    // the position is claimed: only the owner (this thread)
                    // writes it again, with its next push
                    return hpx::optional<T>(items_[position]);
                }

                // reduce pipeline pressure before retrying
                HPX_SMT_PAUSE;
            }
        }

        /// \brief Attempt to pop an item from the given end of the queue.
        ///
        /// Only the owner of the queue may pop from the right. If no items are
        /// left hpx::nullopt is returned.
        template <queue_end Which>
        hpx::optional<T> pop() noexcept
        {
            if constexpr (Which == queue_end::left)
            {
                return pop_left();
            }
            else
            {
                return pop_right();
            }
        }

        constexpr bool empty() const noexcept
        {
            return empty(current_range.data_.load(std::memory_order_relaxed));
        }

        /// \brief The size of the buffer: a push needs last to be less than
        /// it (see the class description for when positions are reused).
        constexpr std::uint32_t capacity() const noexcept
        {
            return capacity_;
        }

    private:
        T* items_;
        std::uint32_t capacity_;
        hpx::util::cache_line_data<std::atomic<pair_type>> current_range;
    };
}    // namespace hpx::concurrency::detail
