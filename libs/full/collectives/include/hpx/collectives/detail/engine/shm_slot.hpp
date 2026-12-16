//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)

#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::collectives::detail {

    // A process-local atomic fallback lock cannot synchronize mappings.
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

    HPX_CXX_EXPORT struct alignas(64) shm_slot_header
    {
        static constexpr std::uint64_t free_state = 0;
        static constexpr std::uint64_t writing_state = ~std::uint64_t{0};

        std::atomic<std::uint64_t> published_gen{0};
        std::atomic<std::uint32_t> remaining_readers{0};
        std::uint32_t payload_bytes = 0;
        std::uint8_t op_kind = 0;
        std::uint8_t flags = 0;
        std::uint8_t reserved[6]{};
    };
    static_assert(sizeof(shm_slot_header) == 64);

    /// Non-owning view. Keep the shm_state alive through the last access.
    HPX_CXX_EXPORT struct shm_slot
    {
        shm_slot_header& header;
        std::size_t slot_size;

        [[nodiscard]] std::byte* payload() const noexcept
        {
            return reinterpret_cast<std::byte*>(&header) +
                sizeof(shm_slot_header);
        }
    };

    /// Probe without touching data that might belong to a different writer.
    HPX_CXX_EXPORT inline bool is_published(
        shm_slot slot, std::uint64_t gen) noexcept
    {
        return gen != 0 && gen != shm_slot_header::writing_state &&
            slot.header.published_gen.load(std::memory_order_acquire) == gen;
    }

    namespace slot_detail {

        template <typename Write>
        bool publish(shm_slot slot, std::uint64_t gen, engine::op_kind kind,
            engine::msg_flags flags, std::size_t bytes, std::uint32_t readers,
            Write write) noexcept
        {
            static_assert(std::is_nothrow_invocable_v<Write&, std::byte*>);
            auto& h = slot.header;
            std::uint64_t expected = shm_slot_header::free_state;
            if (gen == 0 || gen == shm_slot_header::writing_state ||
                readers == 0 || bytes > slot.slot_size || bytes > UINT32_MAX ||
                !h.published_gen.compare_exchange_strong(expected,
                    shm_slot_header::writing_state, std::memory_order_acq_rel,
                    std::memory_order_acquire))
            {
                return false;
            }

            h.op_kind = static_cast<std::uint8_t>(kind);
            h.flags = static_cast<std::uint8_t>(flags);
            h.payload_bytes = static_cast<std::uint32_t>(bytes);
            h.remaining_readers.store(readers, std::memory_order_relaxed);
            write(slot.payload());
            h.published_gen.store(gen, std::memory_order_release);
            return true;
        }
    }    // namespace slot_detail

    /// On false, route just this message through the overflow mailbox.
    /// Zero bytes with a null data pointer encodes an empty contribution.
    HPX_CXX_EXPORT inline bool try_publish(shm_slot slot, std::uint64_t gen,
        engine::op_kind kind, engine::msg_flags flags, void const* data,
        std::size_t bytes, std::uint32_t readers = 1) noexcept
    {
        return (bytes == 0 || data != nullptr) &&
            slot_detail::publish(slot, gen, kind, flags, bytes, readers,
                [=](std::byte* dest) noexcept {
                    if (bytes != 0)
                    {
                        std::memcpy(dest, data, bytes);
                    }
                });
    }

    /// Publish a UTF-8 diagnostic without splitting the last code point.
    HPX_CXX_EXPORT inline bool try_publish_error(shm_slot slot,
        std::uint64_t gen, engine::op_kind kind, std::string_view msg,
        std::uint32_t readers = 1) noexcept
    {
        auto n = msg.size();
        if (n > slot.slot_size)
        {
            n = slot.slot_size;
            while (n &&
                (static_cast<unsigned int>(static_cast<unsigned char>(msg[n])) &
                    0xc0U) == 0x80U)
            {
                --n;
            }
        }
        return try_publish(
            slot, gen, kind, engine::msg_flags::error, msg.data(), n, readers);
    }

    /// Each designated reader must consume exactly once per unique generation.
    /// The callback must copy any needed data before returning or throwing.
    HPX_CXX_EXPORT template <typename Copy>
    bool try_consume(shm_slot slot, std::uint64_t gen,
        engine::op_kind expected_kind, engine::msg_flags& flags,
        std::size_t& bytes, Copy&& copy, std::string* error_text = nullptr)
    {
        if (!is_published(slot, gen))
        {
            return false;
        }

        auto& h = slot.header;
        // The RMW chain carries every reader's accesses to the last reader,
        // which releases the slot to the next writer even on decode failure.
        auto release = hpx::experimental::scope_exit([&]() noexcept {
            if (h.remaining_readers.fetch_sub(1, std::memory_order_acq_rel) ==
                1)
            {
                h.published_gen.store(
                    shm_slot_header::free_state, std::memory_order_release);
            }
        });

        flags = engine::msg_flags::error;
        bytes = 0;
        if (h.op_kind != static_cast<std::uint8_t>(expected_kind) ||
            h.payload_bytes > slot.slot_size ||
            h.flags > static_cast<std::uint8_t>(engine::msg_flags::error))
        {
            if (error_text)
            {
                *error_text = "invalid SHM slot header";
            }
            return true;
        }

        flags = static_cast<engine::msg_flags>(h.flags);
        bytes = h.payload_bytes;
        std::byte const* data = slot.payload();
        if (flags == engine::msg_flags::none)
        {
            HPX_FORWARD(Copy, copy)(data, bytes);
        }
        else if (error_text)
        {
            error_text->assign(reinterpret_cast<char const*>(data), bytes);
        }
        return true;
    }

    /// Encode directly into a claimed slot, without a temporary buffer.
    HPX_CXX_EXPORT template <typename T>
        requires engine::is_shm_eligible_v<T>
    bool try_publish_value(shm_slot slot, std::uint64_t gen,
        engine::op_kind kind, T const& value,
        std::uint32_t readers = 1) noexcept
    {
        if constexpr (engine::is_shm_bitwise_vector_v<T>)
        {
            using element = typename T::value_type;
            std::uint64_t const count = value.size();
            if (count > (SIZE_MAX - sizeof(count)) / sizeof(element))
            {
                return false;
            }
            auto const n = value.size() * sizeof(element);
            return slot_detail::publish(slot, gen, kind,
                engine::msg_flags::none, sizeof(count) + n, readers,
                [&](std::byte* dest) noexcept {
                    std::memcpy(dest, &count, sizeof(count));
                    if (n != 0)
                    {
                        std::memcpy(dest + sizeof(count), value.data(), n);
                    }
                });
        }
        else
        {
            return try_publish(slot, gen, kind, engine::msg_flags::none,
                std::addressof(value), sizeof(T), readers);
        }
    }

    /// Decode a successful contribution inside the try_consume callback.
    HPX_CXX_EXPORT template <typename T>
        requires engine::is_shm_eligible_v<T>
    T shm_decode(void const* data, std::size_t bytes)
    {
        if constexpr (engine::is_shm_bitwise_vector_v<T>)
        {
            using element = typename T::value_type;
            std::uint64_t count;
            if (data && bytes >= sizeof(count))
            {
                std::memcpy(&count, data, sizeof(count));
                auto const n = bytes - sizeof(count);
                if (count <= (SIZE_MAX - sizeof(count)) / sizeof(element) &&
                    count * sizeof(element) == n)
                {
                    T result(static_cast<std::size_t>(count));
                    if (n != 0)
                    {
                        auto const* src = static_cast<std::byte const*>(data);
                        std::memcpy(result.data(), src + sizeof(count), n);
                    }
                    return result;
                }
            }
        }
        else if (data && bytes == sizeof(T))
        {
            T result{};
            std::memcpy(std::addressof(result), data, bytes);
            return result;
        }
        HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "shm_decode",
            "invalid SHM payload size");
    }
}    // namespace hpx::collectives::detail

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
