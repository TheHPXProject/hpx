//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <concepts>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::collectives::detail::engine {

    ///////////////////////////////////////////////////////////////////////////
    /// std::is_copy_constructible_v is true for a std::vector of a move-only
    /// type. This also looks at the elements of the most common wrappers.
    HPX_CXX_EXPORT template <typename T>
    struct is_truly_copy_constructible
      : std::is_copy_constructible<std::remove_cv_t<T>>
    {
    };

    HPX_CXX_EXPORT template <typename T>
    inline constexpr bool is_truly_copy_constructible_v =
        is_truly_copy_constructible<T>::value;

    template <typename T>
    struct is_truly_copy_constructible<T const> : is_truly_copy_constructible<T>
    {
    };

    template <typename T>
    struct is_truly_copy_constructible<T volatile>
      : is_truly_copy_constructible<T>
    {
    };

    template <typename T>
    struct is_truly_copy_constructible<T const volatile>
      : is_truly_copy_constructible<T>
    {
    };

    template <typename E, typename Alloc>
    struct is_truly_copy_constructible<std::vector<E, Alloc>>
      : std::bool_constant<is_truly_copy_constructible_v<E>>
    {
    };

    template <typename A, typename B>
    struct is_truly_copy_constructible<std::pair<A, B>>
      : std::bool_constant<is_truly_copy_constructible_v<A> &&
            is_truly_copy_constructible_v<B>>
    {
    };

    template <typename... Ts>
    struct is_truly_copy_constructible<std::tuple<Ts...>>
      : std::bool_constant<(is_truly_copy_constructible_v<Ts> && ...)>
    {
    };

    template <typename E>
    struct is_truly_copy_constructible<std::optional<E>>
      : std::bool_constant<is_truly_copy_constructible_v<E>>
    {
    };

    template <typename E, std::size_t N>
    struct is_truly_copy_constructible<std::array<E, N>>
      : std::bool_constant<is_truly_copy_constructible_v<E>>
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    /// Fixed-width wire routing header of a mailbox message.
    HPX_CXX_EXPORT struct msg_header
    {
        comm_key comm{};
        std::uint64_t generation = 0;
        std::uint32_t round = 0;
        std::uint32_t sender = 0;
        std::uint32_t dest_site = 0;
        op_kind kind = op_kind::barrier;
        msg_flags flags = msg_flags::none;
        std::uint16_t reserved = 0;

        [[nodiscard]] registry_key key() const noexcept
        {
            return registry_key{comm, dest_site, generation, kind};
        }

        [[nodiscard]] bool is_error() const noexcept
        {
            return flags != msg_flags::none;
        }
    };

    static_assert(std::is_trivially_copyable_v<msg_header>);
    static_assert(sizeof(msg_header) == 40);

    /// Minimal bitwise-serializable payload for barrier and tag-only messages.
    HPX_CXX_EXPORT struct empty_payload
    {
        std::uint8_t dummy = 0;
    };

    static_assert(std::is_trivially_copyable_v<empty_payload>);
}    // namespace hpx::collectives::detail::engine

HPX_IS_BITWISE_SERIALIZABLE(hpx::collectives::detail::engine::msg_header)
HPX_IS_BITWISE_SERIALIZABLE(hpx::collectives::detail::engine::empty_payload)

namespace hpx::collectives::detail::engine {

    ///////////////////////////////////////////////////////////////////////////
    /// Wire payload carrying either an exclusively owned value or an immutable
    /// shared value for multi-peer fan-out sends. Never inspects
    /// shared_ptr::use_count() to mutate shared data.
    HPX_CXX_EXPORT template <typename T>
    class message_payload
    {
    public:
        message_payload() = default;
        message_payload(message_payload&&) = default;

        message_payload& operator=(message_payload&& other)
        {
            if (this != &other)
            {
                shared_ = HPX_MOVE(other.shared_);
                if constexpr (std::is_move_assignable_v<T>)
                {
                    owned_ = HPX_MOVE(other.owned_);
                }
                else
                {
                    owned_.reset();
                    if (other.owned_.has_value())
                    {
                        owned_.emplace(HPX_MOVE(*other.owned_));
                        other.owned_.reset();
                    }
                }
            }
            return *this;
        }

        message_payload(message_payload const& other)
            requires(is_truly_copy_constructible_v<T>)
          : owned_(other.owned_)
          , shared_(other.shared_)
        {
        }

        message_payload& operator=(message_payload const& other)
            requires(is_truly_copy_constructible_v<T>)
        {
            if (this != &other)
            {
                shared_ = other.shared_;
                if constexpr (std::is_copy_assignable_v<T>)
                {
                    owned_ = other.owned_;
                }
                else
                {
                    owned_.reset();
                    if (other.owned_.has_value())
                    {
                        owned_.emplace(*other.owned_);
                    }
                }
            }
            return *this;
        }

        [[nodiscard]] static message_payload from_owned(T&& value)
        {
            message_payload p;
            p.owned_.emplace(HPX_MOVE(value));
            return p;
        }

        [[nodiscard]] static message_payload from_copy(T const& value)
            requires(is_truly_copy_constructible_v<T>)
        {
            message_payload p;
            p.owned_.emplace(value);
            return p;
        }

        [[nodiscard]] static message_payload from_shared(
            std::shared_ptr<T const> data)
        {
            if (!data)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "message_payload::from_shared",
                    "shared payload handle must not be null");
            }
            message_payload p;
            p.shared_ = HPX_MOVE(data);
            return p;
        }

        [[nodiscard]] bool has_value() const noexcept
        {
            return owned_.has_value() || static_cast<bool>(shared_);
        }

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return has_value();
        }

        [[nodiscard]] bool is_owned() const noexcept
        {
            return owned_.has_value();
        }

        [[nodiscard]] T const& get() const
        {
            if (owned_.has_value())
            {
                return *owned_;
            }
            if (shared_)
            {
                return *shared_;
            }
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "message_payload::get", "attempted to read an empty payload");
        }

        [[nodiscard]] T take()
        {
            if (owned_.has_value())
            {
                T value = HPX_MOVE(*owned_);
                owned_.reset();
                return value;
            }
            if (shared_)
            {
                if constexpr (is_truly_copy_constructible_v<T>)
                {
                    T value = *shared_;
                    shared_.reset();
                    return value;
                }
                else
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "message_payload::take",
                        "cannot copy a shared non-copy-constructible payload");
                }
            }
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "message_payload::take",
                "attempted to extract from an empty payload");
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void save(Archive& ar, unsigned) const
        {
            T const& value = get();
            if constexpr (std::is_default_constructible_v<T>)
            {
                ar << value;
            }
            else
            {
                using hpx::serialization::detail::save_construct_data;
                save_construct_data(ar, &value, 0);
                ar << value;
            }
        }

        template <typename Archive>
        void load(Archive& ar, unsigned)
        {
            shared_.reset();
            if constexpr (std::is_default_constructible_v<T>)
            {
                owned_.emplace();
                ar >> *owned_;
            }
            else
            {
                alignas(T) std::byte storage[sizeof(T)];
                T* raw = reinterpret_cast<T*>(storage);
                using hpx::serialization::detail::load_construct_data;
                load_construct_data(ar, raw, 0);
                T* obj = std::launder(raw);
                struct destroy_guard
                {
                    T* ptr;
                    ~destroy_guard()
                    {
                        std::destroy_at(ptr);
                    }
                } guard{obj};
                ar >> *obj;
                owned_.emplace(HPX_MOVE(*obj));
            }
        }

        HPX_SERIALIZATION_SPLIT_MEMBER();

        std::optional<T> owned_;
        std::shared_ptr<T const> shared_;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT inline constexpr char const* mismatch_message =
        "the sites use different operations or payload types for the same "
        "generation";

    /// Extract a human-readable error message without throwing.
    HPX_CXX_EXPORT [[nodiscard]] inline std::string extract_error_message(
        std::exception_ptr const& ep) noexcept
    {
        if (!ep)
        {
            try
            {
                return std::string("unknown collective error");
            }
            catch (...)
            {
                return {};
            }
        }
        try
        {
            std::rethrow_exception(ep);
        }
        catch (std::exception const& e)
        {
            try
            {
                char const* msg = e.what();
                if (msg != nullptr && msg[0] != '\0')
                {
                    return std::string(msg);
                }
                return std::string("collective operation failed");
            }
            catch (...)
            {
                return {};
            }
        }
        catch (...)
        {
            try
            {
                return std::string("unknown collective exception");
            }
            catch (...)
            {
                return {};
            }
        }
    }

    /// Reconstruct an exception_ptr from a propagated error message, with the
    /// original text: hpx::error::locality_was_disconnected if a locality was
    /// lost, hpx::error::bad_parameter if the sites use different operations,
    /// std::runtime_error otherwise.
    HPX_CXX_EXPORT [[nodiscard]] inline std::exception_ptr
    make_remote_error_exception(
        std::string const& message, msg_flags flags = msg_flags::error) noexcept
    {
        try
        {
            if (flags == msg_flags::locality_lost)
            {
                return HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
                    "collective_engine",
                    message.empty() ? std::string("a locality was lost") :
                                      message);
            }
            if (flags == msg_flags::mismatch)
            {
                return HPX_GET_EXCEPTION(
                    hpx::error::bad_parameter, "collective_engine", message);
            }
            return std::make_exception_ptr(std::runtime_error(message.empty() ?
                    std::string("remote collective error") :
                    message));
        }
        catch (...)
        {
            return std::current_exception();
        }
    }

    /// Extract one element from std::vector<T>, handling std::vector<bool>
    /// proxy references cleanly.
    HPX_CXX_EXPORT template <typename T>
    [[nodiscard]] T take_vector_element(std::vector<T>& vec, std::size_t idx)
    {
        if constexpr (std::is_same_v<T, bool>)
        {
            return static_cast<bool>(vec[idx]);
        }
        else
        {
            return HPX_MOVE(vec[idx]);
        }
    }
}    // namespace hpx::collectives::detail::engine

#include <hpx/config/warnings_suffix.hpp>
