//  Copyright (c) 2017-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/serialization/binary_filter.hpp>
#include <hpx/serialization/detail/copy_serialized_data.hpp>
#include <hpx/serialization/serialization_fwd.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <memory>
#include <type_traits>
#endif

namespace hpx::traits {

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Container>
    struct default_serialization_access_data
    {
        using preprocessing_only = std::false_type;

        [[nodiscard]] static constexpr bool is_preprocessing() noexcept
        {
            return false;
        }

        // functions related to output operations
        static constexpr void write(Container& /* cont */,
            std::size_t /* count */, std::size_t /* current */,
            void const* /* address */) noexcept
        {
        }

        static bool flush(serialization::binary_filter* /* filter */,
            Container& /* cont */, std::size_t /* current */,
            std::size_t const size, std::size_t& written) noexcept
        {
            written = size;
            return true;
        }

        // functions related to input operations
        static constexpr void read(Container const& /* cont */,
            std::size_t /* count */, std::size_t /* current */,
            void* /* address */) noexcept
        {
        }

        static constexpr std::size_t init_data(Container const& /* cont */,
            serialization::binary_filter* /* filter */,
            std::size_t /* current */,
            std::size_t const decompressed_size) noexcept
        {
            return decompressed_size;
        }

        static constexpr void reset(Container& /* cont */) noexcept {}
    };

    namespace detail {

        // A container that holds its bytes in contiguous memory
        HPX_CXX_CORE_EXPORT template <typename Container>
        concept contiguous_byte_container =
            std::contiguous_iterator<typename Container::iterator> &&
            sizeof(std::iter_value_t<typename Container::iterator>) == 1 &&
            std::is_trivially_copyable_v<
                std::iter_value_t<typename Container::iterator>>;
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename Container>
    struct serialization_access_data
      : default_serialization_access_data<Container>
    {
        [[nodiscard]] static std::size_t size(Container const& cont) noexcept
        {
            return cont.size();
        }

        static void resize(Container& cont, std::size_t count)
        {
            return cont.resize(cont.size() + count);
        }

        // the memory of a container of bytes, which the archive writes to
        // directly (see serialization::detail::buffer_window)
        [[nodiscard]] static char* direct_write_data(Container& cont) noexcept
            requires(detail::contiguous_byte_container<Container>)
        {
            // the elements are bytes (char, unsigned char or std::byte), so
            // char may access their memory
            return reinterpret_cast<char*>(std::to_address(cont.begin()));
        }

        HPX_FORCEINLINE static void write(Container& cont,
            std::size_t const count, std::size_t const current,
            void const* address) noexcept
        {
            serialization::detail::copy_serialized_data(
                &cont[current], address, count);
        }

        static bool flush(serialization::binary_filter* filter, Container& cont,
            std::size_t const current, std::size_t const size,
            std::size_t& written)
        {
            return filter->flush(&cont[current], size, written);
        }

        // functions related to input operations

        // the memory of a container of bytes, which the archive reads from
        // directly (see serialization::detail::buffer_window)
        [[nodiscard]] static char const* direct_read_data(
            Container const& cont) noexcept
            requires(detail::contiguous_byte_container<Container>)
        {
            // the elements are bytes (char, unsigned char or std::byte), so
            // char may access their memory
            return reinterpret_cast<char const*>(std::to_address(cont.begin()));
        }

        HPX_FORCEINLINE static void read(Container const& cont,
            std::size_t const count, std::size_t const current,
            void* address) noexcept
        {
            serialization::detail::copy_serialized_data(
                address, &cont[current], count);
        }

        static std::size_t init_data(Container const& cont,
            serialization::binary_filter* filter, std::size_t const current,
            std::size_t const decompressed_size)
        {
            return filter->init_data(
                &cont[current], cont.size() - current, decompressed_size);
        }
    };

    template <typename Container>
    struct serialization_access_data<Container const>
      : serialization_access_data<Container>
    {
    };
}    // namespace hpx::traits
