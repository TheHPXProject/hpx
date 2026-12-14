//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/assertion.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>
#include <utility>
#endif

#if !defined(HPX_HAVE_CXX20_ATOMIC_REF) &&                                     \
    !defined(HPX_HAVE_CXX_ATOMIC_BUILTINS)
#error "hpx::atomic_ref needs std::atomic_ref or the __atomic builtins"
#endif

namespace hpx {

#if defined(HPX_HAVE_CXX20_ATOMIC_REF)

    /// Atomic operations on an object that isn't atomic itself:
    /// std::atomic_ref where the standard library has it.
    HPX_CXX_CORE_EXPORT template <typename T>
    using atomic_ref = std::atomic_ref<T>;

#else

    namespace detail {

        HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr int atomic_ref_order(
            std::memory_order const order) noexcept
        {
            switch (order)
            {
            case std::memory_order_relaxed:
                return __ATOMIC_RELAXED;
            case std::memory_order_consume:
                return __ATOMIC_CONSUME;
            case std::memory_order_acquire:
                return __ATOMIC_ACQUIRE;
            case std::memory_order_release:
                return __ATOMIC_RELEASE;
            case std::memory_order_acq_rel:
                return __ATOMIC_ACQ_REL;
            default:
                return __ATOMIC_SEQ_CST;
            }
        }

        // the failure order of a compare-exchange given one order
        HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr std::memory_order
        atomic_ref_failure_order(std::memory_order const order) noexcept
        {
            if (order == std::memory_order_acq_rel)
            {
                return std::memory_order_acquire;
            }
            if (order == std::memory_order_release)
            {
                return std::memory_order_relaxed;
            }
            return order;
        }
    }    // namespace detail

    /// Atomic operations on an object that isn't atomic itself, for standard
    /// libraries without std::atomic_ref (libc++ before 19): the members of
    /// std::atomic_ref except wait and notify, on the compiler's __atomic
    /// builtins, for trivially copyable types of 1, 2, 4 or 8 bytes. The
    /// object must be aligned to required_alignment (as for std::atomic_ref);
    /// the builtins then compile to lock-free instructions, without calls
    /// into libatomic, and a type for which they wouldn't is rejected.
    HPX_CXX_CORE_EXPORT template <typename T>
    class atomic_ref
    {
        static_assert(std::is_trivially_copyable_v<T>,
            "hpx::atomic_ref needs a trivially copyable type");
        static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 ||
                sizeof(T) == 8,
            "hpx::atomic_ref supports types of 1, 2, 4 or 8 bytes");

        // the kinds of T with arithmetic members (before the members whose
        // requires-clauses use them)
        static constexpr bool is_integral =
            std::is_integral_v<T> && !std::is_same_v<T, bool>;
        static constexpr bool is_object_pointer =
            std::is_pointer_v<T> && std::is_object_v<std::remove_pointer_t<T>>;

    public:
        using value_type = T;

        static constexpr std::size_t required_alignment = sizeof(T) >
                alignof(T) ?
            sizeof(T) :
            alignof(T);

        static constexpr bool is_always_lock_free =
            __atomic_always_lock_free(sizeof(T), nullptr);

        static_assert(is_always_lock_free,
            "hpx::atomic_ref without std::atomic_ref needs a type the "
            "__atomic builtins handle with lock-free instructions");

        explicit atomic_ref(T& obj) noexcept
          : ptr_(std::addressof(obj))
        {
            HPX_ASSERT(
                reinterpret_cast<std::uintptr_t>(ptr_) % required_alignment ==
                0);
        }

        atomic_ref(atomic_ref const&) noexcept = default;
        atomic_ref& operator=(atomic_ref const&) = delete;

        T operator=(T desired) const noexcept
        {
            store(desired);
            return desired;
        }

        operator T() const noexcept
        {
            return load();
        }

        [[nodiscard]] bool is_lock_free() const noexcept
        {
            return __atomic_is_lock_free(sizeof(T), ptr_);
        }

        void store(T desired,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
        {
            clear_padding(desired);
            __atomic_store(
                ptr_, std::addressof(desired), detail::atomic_ref_order(order));
        }

        [[nodiscard]] T load(std::memory_order const order =
                                 std::memory_order_seq_cst) const noexcept
        {
            // the result in raw storage: T need not be default constructible
            alignas(required_alignment) unsigned char result[sizeof(T)];
            __atomic_load(ptr_, reinterpret_cast<aligned_type*>(result),
                detail::atomic_ref_order(order));
            return std::bit_cast<T>(result);
        }

        T exchange(T desired,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
        {
            clear_padding(desired);
            alignas(required_alignment) unsigned char result[sizeof(T)];
            __atomic_exchange(ptr_, std::addressof(desired),
                reinterpret_cast<aligned_type*>(result),
                detail::atomic_ref_order(order));
            return std::bit_cast<T>(result);
        }

        bool compare_exchange_weak(T& expected, T desired,
            std::memory_order const success,
            std::memory_order const failure) const noexcept
        {
            return compare_exchange(expected, desired, true, success, failure);
        }

        bool compare_exchange_weak(T& expected, T desired,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
        {
            return compare_exchange_weak(expected, desired, order,
                detail::atomic_ref_failure_order(order));
        }

        bool compare_exchange_strong(T& expected, T desired,
            std::memory_order const success,
            std::memory_order const failure) const noexcept
        {
            return compare_exchange(expected, desired, false, success, failure);
        }

        bool compare_exchange_strong(T& expected, T desired,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
        {
            return compare_exchange_strong(expected, desired, order,
                detail::atomic_ref_failure_order(order));
        }

        // integral types (except bool)
        T fetch_add(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(is_integral)
        {
            return __atomic_fetch_add(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        T fetch_sub(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(is_integral)
        {
            return __atomic_fetch_sub(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        T fetch_and(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(is_integral)
        {
            return __atomic_fetch_and(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        T fetch_or(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(is_integral)
        {
            return __atomic_fetch_or(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        T fetch_xor(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(is_integral)
        {
            return __atomic_fetch_xor(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        // the operators return the new value from the builtins that compute
        // it (wrapping as the atomic operation does), not by repeating the
        // operation on the old value, which could overflow
        T operator&=(T arg) const noexcept
            requires(is_integral)
        {
            return __atomic_and_fetch(ptr_, arg, __ATOMIC_SEQ_CST);
        }

        T operator|=(T arg) const noexcept
            requires(is_integral)
        {
            return __atomic_or_fetch(ptr_, arg, __ATOMIC_SEQ_CST);
        }

        T operator^=(T arg) const noexcept
            requires(is_integral)
        {
            return __atomic_xor_fetch(ptr_, arg, __ATOMIC_SEQ_CST);
        }

        // pointers to objects: in units of the object, as for std::atomic_ref
        T fetch_add(std::ptrdiff_t const arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(is_object_pointer)
        {
            return __atomic_fetch_add(
                ptr_, byte_offset(arg), detail::atomic_ref_order(order));
        }

        T fetch_sub(std::ptrdiff_t const arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(is_object_pointer)
        {
            return __atomic_fetch_sub(
                ptr_, byte_offset(arg), detail::atomic_ref_order(order));
        }

        T operator+=(std::ptrdiff_t const arg) const noexcept
            requires(is_object_pointer)
        {
            return __atomic_add_fetch(ptr_, byte_offset(arg), __ATOMIC_SEQ_CST);
        }

        T operator-=(std::ptrdiff_t const arg) const noexcept
            requires(is_object_pointer)
        {
            return __atomic_sub_fetch(ptr_, byte_offset(arg), __ATOMIC_SEQ_CST);
        }

        // floating point types: through compare-exchange
        T fetch_add(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(std::is_floating_point_v<T>)
        {
            return update_floating_point(arg, order).first;
        }

        T fetch_sub(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(std::is_floating_point_v<T>)
        {
            return update_floating_point(-arg, order).first;
        }

        T operator+=(T arg) const noexcept
            requires(is_integral || std::is_floating_point_v<T>)
        {
            if constexpr (is_integral)
            {
                return __atomic_add_fetch(ptr_, arg, __ATOMIC_SEQ_CST);
            }
            else
            {
                return update_floating_point(arg, std::memory_order_seq_cst)
                    .second;
            }
        }

        T operator-=(T arg) const noexcept
            requires(is_integral || std::is_floating_point_v<T>)
        {
            if constexpr (is_integral)
            {
                return __atomic_sub_fetch(ptr_, arg, __ATOMIC_SEQ_CST);
            }
            else
            {
                return update_floating_point(-arg, std::memory_order_seq_cst)
                    .second;
            }
        }

        // integral types and pointers to objects
        T operator++() const noexcept
            requires(is_integral || is_object_pointer)
        {
            return __atomic_add_fetch(ptr_, one(), __ATOMIC_SEQ_CST);
        }

        T operator++(int) const noexcept
            requires(is_integral || is_object_pointer)
        {
            return fetch_add(1);
        }

        T operator--() const noexcept
            requires(is_integral || is_object_pointer)
        {
            return __atomic_sub_fetch(ptr_, one(), __ATOMIC_SEQ_CST);
        }

        T operator--(int) const noexcept
            requires(is_integral || is_object_pointer)
        {
            return fetch_sub(1);
        }

    private:
        // the offset in bytes of arg objects, for the builtins on pointers:
        // computed without signed overflow (the address it gives may be
        // undefined, as for std::atomic_ref, the multiplication not)
        static std::ptrdiff_t byte_offset(std::ptrdiff_t const arg) noexcept
        {
            return static_cast<std::ptrdiff_t>(static_cast<std::size_t>(arg) *
                sizeof(std::remove_pointer_t<T>));
        }

        // the step of ++ and --: 1, or one object for a pointer
        static auto one() noexcept
        {
            if constexpr (is_object_pointer)
            {
                return byte_offset(1);
            }
            else
            {
                return T(1);
            }
        }

        // adds arg through compare-exchange, gives the old and the new value
        std::pair<T, T> update_floating_point(
            T const arg, std::memory_order const order) const noexcept
        {
            T old = load(std::memory_order_relaxed);
            T desired = old + arg;
            while (!compare_exchange_weak(
                old, desired, order, std::memory_order_relaxed))
            {
                desired = old + arg;
            }
            return {old, desired};
        }

        // a type whose object representation holds more than its value
        // (padding bits): compare-exchange compares value representations,
        // as std::atomic_ref does
#if defined(__has_builtin)
#if __has_builtin(__builtin_clear_padding)
#define HPX_ATOMIC_REF_CLEAR_PADDING
#endif
#endif
#if defined(HPX_ATOMIC_REF_CLEAR_PADDING)
        static constexpr bool may_have_padding =
            !std::has_unique_object_representations_v<T> &&
            !std::is_floating_point_v<T>;
#else
        static constexpr bool may_have_padding = false;
#endif

        static void clear_padding([[maybe_unused]] T& value) noexcept
        {
            if constexpr (may_have_padding)
            {
#if defined(HPX_ATOMIC_REF_CLEAR_PADDING)
                __builtin_clear_padding(std::addressof(value));
#endif
            }
        }

        bool compare_exchange(T& expected, T desired, bool const weak,
            std::memory_order const success,
            std::memory_order const failure) const noexcept
        {
            clear_padding(desired);
            if constexpr (!may_have_padding)
            {
                return __atomic_compare_exchange(ptr_, std::addressof(expected),
                    std::addressof(desired), weak,
                    detail::atomic_ref_order(success),
                    detail::atomic_ref_order(failure));
            }
            else
            {
                // compare without the padding, on a copy of expected: retry
                // with the stored bits while the stored object differs from
                // expected only in its padding. expected is written only on
                // failure, with the stored object
                T value = expected;
                clear_padding(value);
                T compared = value;
                for (;;)
                {
                    if (__atomic_compare_exchange(ptr_,
                            std::addressof(compared), std::addressof(desired),
                            weak, detail::atomic_ref_order(success),
                            detail::atomic_ref_order(failure)))
                    {
                        return true;
                    }

                    // compared now holds the stored object representation
                    T current = compared;
                    clear_padding(current);
                    if (std::memcmp(std::addressof(current),
                            std::addressof(value), sizeof(T)) != 0)
                    {
                        expected = compared;
                        return false;
                    }
                }
            }
        }
#undef HPX_ATOMIC_REF_CLEAR_PADDING

        // T known to be aligned to required_alignment, so that the builtins
        // compile to lock-free instructions (with T's own alignment, a type
        // like a pair of 4 byte integers would need libatomic's functions)
        using aligned_type [[gnu::aligned(required_alignment)]] = T;

        aligned_type* ptr_;
    };

#endif
}    // namespace hpx
