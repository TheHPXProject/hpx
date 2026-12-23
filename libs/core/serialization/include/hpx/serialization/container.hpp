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
#include <hpx/serialization/serialization_chunk.hpp>

#include <cstddef>

namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT struct erased_output_container
    {
        virtual ~erased_output_container() = default;

        // The archive writes a value directly into the memory of the
        // container if it ends before write_limit_ (see
        // output_archive::save_binary), and calls save_binary otherwise. The
        // container keeps write_data_ and write_limit_ up to date: the limit
        // is the end of the memory it can be written to without growing it
        // or starting a new chunk, 0 where it can't be written to directly.
        char* write_data_ = nullptr;
        std::size_t write_limit_ = 0;

        // the position the next value is written to
        std::size_t current_ = 0;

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
    };

    HPX_CXX_CORE_EXPORT struct erased_input_container
    {
        virtual ~erased_input_container() = default;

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
    };
}    // namespace hpx::serialization
