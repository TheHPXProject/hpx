//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2014 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/basic_archive.hpp>
#include <hpx/serialization/binary_filter.hpp>
#include <hpx/serialization/detail/buffer_window.hpp>
#include <hpx/serialization/serialization_chunk.hpp>

#include <cstddef>

namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT struct erased_output_container
    {
        virtual ~erased_output_container() = default;

        // The archive saves a value through the window if it can, and calls
        // save_binary otherwise. The container keeps the window up to date.
        detail::buffer_window window_;

        [[nodiscard]] virtual bool is_preprocessing() const noexcept
        {
            return false;
        }
        virtual void set_filter(binary_filter* filter) = 0;
        virtual std::size_t save_binary(detail::fundamental_types t,
            void const* address, std::size_t count) = 0;
        virtual std::size_t save_binary_chunk(detail::fundamental_types t,
            void const* address, std::size_t count, chunk_memory memory) = 0;
        virtual void reset() = 0;
        virtual std::size_t get_num_chunks() const noexcept = 0;
        [[nodiscard]] virtual std::size_t
        get_zero_copy_serialization_threshold() const noexcept = 0;
        virtual void flush() = 0;

        // Whether the window still refers to the memory of the container (for
        // the assertions of the archive)
        [[nodiscard]] virtual bool window_fits_container() const noexcept
        {
            return true;
        }
    };

    HPX_CXX_CORE_EXPORT struct erased_input_container
    {
        virtual ~erased_input_container() = default;

        // The archive loads a value through the window if it can, and calls
        // load_binary otherwise. The container keeps the window up to date.
        detail::buffer_window window_;

        [[nodiscard]] virtual bool is_preprocessing() const noexcept
        {
            return false;
        }
        virtual void set_filter(binary_filter* filter) = 0;
        virtual void set_zero_copy_serialization_threshold(
            std::size_t zero_copy_serialization_threshold) = 0;
        [[nodiscard]] virtual std::size_t
        get_zero_copy_serialization_threshold() const noexcept = 0;
        virtual std::size_t load_binary(detail::fundamental_types expected,
            void* address, std::size_t count) = 0;
        virtual std::size_t load_binary_chunk(
            detail::fundamental_types expected, void* address,
            std::size_t count, bool allow_zero_copy_receive,
            chunk_memory memory) = 0;

        // The number of bytes load_binary can still read, the largest possible
        // value if a filter is used (its data size isn't known).
        [[nodiscard]] virtual std::size_t bytes_left() const noexcept = 0;
        // Whether the array to be read next is a zero-copy chunk of the given
        // size.
        [[nodiscard]] virtual bool next_is_chunk(
            std::size_t size) const noexcept = 0;
    };
}    // namespace hpx::serialization
