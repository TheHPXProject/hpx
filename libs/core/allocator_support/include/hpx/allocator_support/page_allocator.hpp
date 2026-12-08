//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <limits>
#include <new>
#endif

namespace hpx::util {

    /// The size of a memory page on the systems HPX runs on (the smallest
    /// one where there are several).
    HPX_CXX_CORE_EXPORT inline constexpr std::size_t memory_page_size = 4096;

    /// An allocator that gives each allocation whole memory pages of its own:
    /// it aligns the memory to \a memory_page_size and rounds its size up to
    /// a multiple of it, so that no other allocation shares a page with it.
    ///
    /// Frequent writes to a cache line make the other lines of the same page
    /// miss more often (probably through the L2 streamer of x86 processors,
    /// which works within a page). Data that many threads read all the time
    /// can be kept apart from data that is written while they run with this
    /// allocator, whoever allocated that data.
    ///
    /// \tparam T The type of the elements.
    HPX_CXX_CORE_EXPORT template <typename T>
    struct page_allocator
    {
        using value_type = T;

        page_allocator() = default;

        template <typename U>
        constexpr explicit page_allocator(page_allocator<U> const&) noexcept
        {
        }

        /// The number of bytes an allocation of \a n elements takes.
        [[nodiscard]] static constexpr std::size_t allocation_size(
            std::size_t const n) noexcept
        {
            return (n * sizeof(T) + memory_page_size - 1) / memory_page_size *
                memory_page_size;
        }

        [[nodiscard]] T* allocate(std::size_t const n)
        {
            if (n > max_size())
            {
                throw std::bad_array_new_length();
            }
            return static_cast<T*>(::operator new(
                allocation_size(n), std::align_val_t{memory_page_size}));
        }

        void deallocate(T* p, [[maybe_unused]] std::size_t const n) noexcept
        {
#if defined(HPX_HAVE_CXX14_DELETE_OPERATOR_WITH_SIZE)
            ::operator delete(
                p, allocation_size(n), std::align_val_t{memory_page_size});
#else
            ::operator delete(p, std::align_val_t{memory_page_size});
#endif
        }

        [[nodiscard]] static constexpr std::size_t max_size() noexcept
        {
            return ((std::numeric_limits<std::size_t>::max)() -
                       memory_page_size) /
                sizeof(T);
        }

        template <typename U>
        friend constexpr bool operator==(
            page_allocator const&, page_allocator<U> const&) noexcept
        {
            return true;
        }
    };
}    // namespace hpx::util
