//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/execution/algorithms/detail/is_negative.hpp>

#include <cstddef>
#include <cstdlib>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename InputIterator, typename Distance>
    HPX_HOST_DEVICE constexpr void advance_impl(
        InputIterator& i, Distance n, std::random_access_iterator_tag) noexcept
    {
        i += n;
    }

    HPX_CXX_CORE_EXPORT template <typename InputIterator, typename Distance>
    HPX_HOST_DEVICE constexpr void advance_impl(
        InputIterator& i, Distance n, std::bidirectional_iterator_tag) noexcept
    {
        if (n < 0)
        {
            while (n++)
                --i;
        }
        else
        {
            while (n--)
                ++i;
        }
    }

    HPX_CXX_CORE_EXPORT template <typename InputIterator, typename Distance>
    HPX_HOST_DEVICE constexpr void advance_impl(
        InputIterator& i, Distance n, std::input_iterator_tag) noexcept
    {
#if defined(HPX_INTEL_VERSION)
#pragma warning(push)
#pragma warning(disable : 186)
#endif
        HPX_ASSERT(n >= 0);
#if defined(HPX_INTEL_VERSION)
#pragma warning(pop)
#endif
        while (n--)
            ++i;
    }

    HPX_CXX_CORE_EXPORT template <typename InputIterator, typename Distance>
    HPX_HOST_DEVICE constexpr void advance(
        InputIterator& i, Distance n) noexcept
    {
        advance_impl(i, n,
            typename std::iterator_traits<InputIterator>::iterator_category());
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iterable, typename Enable = void>
    struct calculate_distance
    {
        template <typename T1, typename T2>
        HPX_FORCEINLINE constexpr static std::size_t call(T1 t1,
            T2 t2) noexcept(noexcept(std::declval<T1>() - std::declval<T2>()))
        {
            return std::size_t(t2 - t1);
        }
    };

    template <typename Iterable>
    struct calculate_distance<Iterable,
        std::enable_if_t<hpx::traits::is_iterator_v<Iterable>>>
    {
        template <typename Iter1, typename Iter2>
        HPX_FORCEINLINE constexpr static std::size_t call(
            Iter1 iter1, Iter2 iter2)
        {
            return static_cast<std::size_t>(std::distance(iter1, iter2));
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Iterable>
    HPX_FORCEINLINE constexpr std::size_t distance(
        Iterable iter1, Iterable iter2)
    {
        return calculate_distance<std::decay_t<Iterable>>::call(iter1, iter2);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iterable, typename Enable = void>
    struct calculate_next
    {
        template <typename T, typename Stride>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr static T call(
            T t1, Stride offset)
        {
            return T(t1 + offset);
        }

        template <typename T, typename Stride>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr static T call(
            T t, std::size_t max_count, Stride& offset)
        {
            if constexpr (std::is_signed_v<Stride>)
            {
                if (is_negative(offset))
                {
                    offset = Stride(negate(
                        // NVCC seems to have a bug with std::min...
                        max_count < std::size_t(negate(offset)) ?
                            max_count :
                            negate(offset)));
                    return T(t + offset);
                }

                // NVCC seems to have a bug with std::min...
                offset = Stride(
                    max_count < std::size_t(offset) ? max_count : offset);
                return T(t + offset);
            }
            else
            {
                // NVCC seems to have a bug with std::min...
                offset = max_count < offset ? max_count : offset;
                return T(t + offset);
            }
        }
    };

    template <typename Iterable>
    struct calculate_next<Iterable,
        std::enable_if_t<hpx::traits::is_iterator_v<Iterable> &&
            !std::bidirectional_iterator<Iterable>>>
    {
        template <typename Iter, typename Stride>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr static Iter call(
            Iter iter, Stride offset)
        {
#if (defined(HPX_HAVE_CUDA) && defined(__CUDACC__)) || defined(HPX_HAVE_HIP)
            hpx::parallel::detail::advance(iter, offset);
#else
            std::advance(iter, offset);
#endif
            return iter;
        }

        template <typename Iter, typename Stride>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr static Iter call(
            Iter iter, std::size_t max_count, Stride& offset)
        {
            // anything less than a bidirectional iterator does not support
            // negative offsets
            HPX_ASSERT(!std::is_signed_v<Stride> || !is_negative(offset));

            // NVCC seems to have a bug with std::min...
            offset =
                Stride(max_count < std::size_t(offset) ? max_count : offset);

            // advance through the end or max number of elements
            for (Stride count = offset; count != 0; (void) ++iter, --count)
                /**/;

            return iter;
        }
    };

    template <typename Iterable>
    struct calculate_next<Iterable,
        std::enable_if_t<std::bidirectional_iterator<Iterable>>>
    {
        template <typename Iter, typename Stride>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr static Iter call(
            Iter iter, Stride offset)
        {
#if (defined(HPX_HAVE_CUDA) && defined(__CUDACC__)) || defined(HPX_HAVE_HIP)
            hpx::parallel::detail::advance(iter, offset);
#else
            std::advance(iter, offset);
#endif
            return iter;
        }

        template <typename Iter, typename Stride>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr static Iter call(
            Iter iter, std::size_t max_count, Stride& offset)
        {
            if constexpr (std::is_signed_v<Stride>)
            {
                // advance through the end or max number of elements
                if (!is_negative(offset))
                {
                    // NVCC seems to have a bug with std::min...
                    offset = Stride(
                        max_count < std::size_t(offset) ? max_count : offset);
#if (defined(HPX_HAVE_CUDA) && defined(__CUDACC__)) || defined(HPX_HAVE_HIP)
                    hpx::parallel::detail::advance(iter, offset);
#else
                    std::advance(iter, offset);
#endif
                }
                else
                {
                    offset = negate(Stride(
                        // NVCC seems to have a bug with std::min...
                        max_count < negate(offset) ? max_count :
                                                     negate(offset)));
#if (defined(HPX_HAVE_CUDA) && defined(__CUDACC__)) || defined(HPX_HAVE_HIP)
                    hpx::parallel::detail::advance(iter, offset);
#else
                    std::advance(iter, offset);
#endif
                }
            }
            else
            {
                // advance through the end or max number of elements
                // NVCC seems to have a bug with std::min...
                offset = Stride(
                    max_count < std::size_t(offset) ? max_count : offset);
#if (defined(HPX_HAVE_CUDA) && defined(__CUDACC__)) || defined(HPX_HAVE_HIP)
                hpx::parallel::detail::advance(iter, offset);
#else
                std::advance(iter, offset);
#endif
            }
            return iter;
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Iterable, typename Stride>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iterable next(
        Iterable iter, Stride offset)
    {
        return calculate_next<std::decay_t<Iterable>>::call(iter, offset);
    }

    HPX_CXX_CORE_EXPORT template <typename Iterable, typename Stride>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Iterable next(
        Iterable iter, std::size_t max_count, Stride offset)
    {
        return calculate_next<std::decay_t<Iterable>>::call(
            iter, max_count, offset);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct equal_to
    {
        template <typename T1, typename T2,
            typename Enable = std::enable_if_t<
                hpx::traits::is_equality_comparable_with_v<T1, T2>>>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1&& t1, T2&& t2) const
            noexcept(noexcept(std::declval<T1>() == std::declval<T2>()))
        {
            return t1 == t2;
        }
    };

    HPX_CXX_CORE_EXPORT struct not_equal_to
    {
        template <typename T1, typename T2,
            typename Enable = std::enable_if_t<
                hpx::traits::is_equality_comparable_with_v<T1, T2>>>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1&& t1, T2&& t2) const
            noexcept(noexcept(std::declval<T1>() != std::declval<T2>()))
        {
            return t1 != t2;
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Value>
    struct compare_to
    {
        HPX_HOST_DEVICE HPX_FORCEINLINE explicit compare_to(
            Value&& val) noexcept
          : value_(HPX_MOVE(val))
        {
        }
        HPX_HOST_DEVICE HPX_FORCEINLINE explicit compare_to(Value const& val)
          : value_(val)
        {
        }

        template <typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T const& t) const
            noexcept(noexcept(std::declval<Value const&>() == t))
                -> decltype(std::declval<Value const&>() == t)
        {
            return value_ == t;
        }

        Value value_;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct less
    {
        template <typename T1, typename T2>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1&& t1, T2&& t2) const
            noexcept(noexcept(std::declval<T1>() < std::declval<T2>()))
                -> decltype(std::declval<T1>() < std::declval<T2>())
        {
            return HPX_FORWARD(T1, t1) < HPX_FORWARD(T2, t2);
        }
    };

    HPX_CXX_CORE_EXPORT struct greater
    {
        template <typename T1, typename T2>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1&& t1, T2&& t2) const
            noexcept(noexcept(std::declval<T1>() > std::declval<T2>()))
                -> decltype(std::declval<T1>() > std::declval<T2>())
        {
            return HPX_FORWARD(T1, t1) > HPX_FORWARD(T2, t2);
        }
    };

    HPX_CXX_CORE_EXPORT struct greater_equal
    {
        template <typename T1, typename T2>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1&& t1, T2&& t2) const
            noexcept(noexcept(std::declval<T1>() >= std::declval<T2>()))
        {
            return HPX_FORWARD(T1, t1) >= HPX_FORWARD(T2, t2);
        }
    };

    HPX_CXX_CORE_EXPORT struct less_equal
    {
        template <typename T1, typename T2>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1&& t1, T2&& t2) const
            noexcept(noexcept(std::declval<T1>() <= std::declval<T2>()))
        {
            return HPX_FORWARD(T1, t1) <= HPX_FORWARD(T2, t2);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T>
    struct min_of
    {
        constexpr T operator()(T const& t1, T const& t2) const
            noexcept(noexcept(std::declval<T>() < std::declval<T>()))
        {
            // NVCC seems to have a bug with std::min...
            return t1 < t2 ? t1 : t2;
        }
    };

    HPX_CXX_CORE_EXPORT template <typename T>
    struct max_of
    {
        constexpr T operator()(T const& t1, T const& t2) const
            noexcept(noexcept(std::declval<T>() > std::declval<T>()))
        {
            return (std::max) (t1, t2);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct plus
    {
        template <typename T1, typename T2>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1 const& t1, T2 const& t2) const
            noexcept(noexcept(std::declval<T1>() + std::declval<T2>()))
                -> decltype(t1 + t2)
        {
            return t1 + t2;
        }
    };

    HPX_CXX_CORE_EXPORT struct minus
    {
        template <typename T1, typename T2>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1 const& t1, T2 const& t2) const
            noexcept(noexcept(std::declval<T1>() - std::declval<T2>()))
                -> decltype(t1 - t2)
        {
            return t1 - t2;
        }
    };

    HPX_CXX_CORE_EXPORT struct multiplies
    {
        template <typename T1, typename T2>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T1 const& t1, T2 const& t2) const
            noexcept(noexcept(std::declval<T1>() * std::declval<T2>()))
                -> decltype(t1 * t2)
        {
            return t1 * t2;
        }
    };

    HPX_CXX_CORE_EXPORT struct divides
    {
        template <typename T1, typename T2>
        constexpr auto operator()(T1 const& t1, T2 const& t2) const
            noexcept(noexcept(std::declval<T1>() / std::declval<T2>()))
                -> decltype(t1 / t2)
        {
            return t1 / t2;
        }
    };

    HPX_CXX_CORE_EXPORT struct square
    {
        template <typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            T const& t) const
            noexcept(noexcept(std::declval<T>() * std::declval<T>()))
                -> decltype(t * t)
        {
            return t * t;
        }
    };
}    // namespace hpx::parallel::detail

// The operations above run for about a nanosecond on builtin types. All but
// division cost about the bytes of their operands (see
// hpx::traits::is_memory_bound_builtin_operation).
#define HPX_TASK_SIZE_BUILTIN_OPERATION(op)                                    \
    template <>                                                                \
    struct hpx::traits::is_transparent_builtin_operation<                      \
        ::hpx::parallel::detail::op> : std::true_type                          \
    {                                                                          \
    } /**/

HPX_TASK_SIZE_BUILTIN_OPERATION(equal_to);
HPX_TASK_SIZE_BUILTIN_OPERATION(not_equal_to);
HPX_TASK_SIZE_BUILTIN_OPERATION(less);
HPX_TASK_SIZE_BUILTIN_OPERATION(greater);
HPX_TASK_SIZE_BUILTIN_OPERATION(greater_equal);
HPX_TASK_SIZE_BUILTIN_OPERATION(less_equal);
HPX_TASK_SIZE_BUILTIN_OPERATION(plus);
HPX_TASK_SIZE_BUILTIN_OPERATION(minus);
HPX_TASK_SIZE_BUILTIN_OPERATION(multiplies);
HPX_TASK_SIZE_BUILTIN_OPERATION(divides);
HPX_TASK_SIZE_BUILTIN_OPERATION(square);

#undef HPX_TASK_SIZE_BUILTIN_OPERATION

#define HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(op)                               \
    template <>                                                                \
    struct hpx::traits::is_memory_bound_builtin_operation<                     \
        ::hpx::parallel::detail::op> : std::true_type                          \
    {                                                                          \
    } /**/

HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(equal_to);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(not_equal_to);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(less);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(greater);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(greater_equal);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(less_equal);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(plus);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(minus);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(multiplies);
HPX_TASK_SIZE_MEMORY_BOUND_OPERATION(square);

#undef HPX_TASK_SIZE_MEMORY_BOUND_OPERATION

// less and greater compare any two values with < and >, equal_to with ==.
template <typename T>
struct hpx::traits::comparator_order<hpx::parallel::detail::less, T>
  : std::integral_constant<hpx::traits::comparison_order,
        hpx::traits::comparison_order::ascending>
{
};

template <typename T>
struct hpx::traits::comparator_order<hpx::parallel::detail::greater, T>
  : std::integral_constant<hpx::traits::comparison_order,
        hpx::traits::comparison_order::descending>
{
};

template <typename T>
struct hpx::traits::is_equality_predicate<hpx::parallel::detail::equal_to, T>
  : std::true_type
{
};

// not_equal_to, less_equal and greater_equal compare any two values with !=,
// <= and >=.
#define HPX_TRAITS_DETAIL_COMPARISON(op)                                       \
    template <typename T>                                                      \
    struct hpx::traits::comparison_of<::hpx::parallel::detail::op, T>          \
      : std::integral_constant<hpx::traits::comparison_kind,                   \
            hpx::traits::comparison_kind::op>                                  \
    {                                                                          \
    } /**/

HPX_TRAITS_DETAIL_COMPARISON(not_equal_to);
HPX_TRAITS_DETAIL_COMPARISON(less_equal);
HPX_TRAITS_DETAIL_COMPARISON(greater_equal);

#undef HPX_TRAITS_DETAIL_COMPARISON

// plus, minus, multiplies and divides apply their operation to any two
// values, min_of<T> and max_of<T> to values of type T.
#define HPX_TRAITS_DETAIL_BINARY_OPERATION(op)                                 \
    template <typename T>                                                      \
    struct hpx::traits::binary_operation_of<::hpx::parallel::detail::op, T>    \
      : std::integral_constant<hpx::traits::binary_operation,                  \
            hpx::traits::binary_operation::op>                                 \
    {                                                                          \
    } /**/

HPX_TRAITS_DETAIL_BINARY_OPERATION(plus);
HPX_TRAITS_DETAIL_BINARY_OPERATION(minus);
HPX_TRAITS_DETAIL_BINARY_OPERATION(multiplies);
HPX_TRAITS_DETAIL_BINARY_OPERATION(divides);

#undef HPX_TRAITS_DETAIL_BINARY_OPERATION

// square multiplies any value with itself.
template <typename T>
struct hpx::traits::unary_operation_of<hpx::parallel::detail::square, T>
  : std::integral_constant<hpx::traits::unary_operation,
        hpx::traits::unary_operation::square>
{
};

template <typename T>
struct hpx::traits::binary_operation_of<hpx::parallel::detail::min_of<T>, T>
  : std::integral_constant<hpx::traits::binary_operation,
        hpx::traits::binary_operation::minimum>
{
};

template <typename T>
struct hpx::traits::binary_operation_of<hpx::parallel::detail::max_of<T>, T>
  : std::integral_constant<hpx::traits::binary_operation,
        hpx::traits::binary_operation::maximum>
{
};

// min_of and max_of name the type of their operands.
template <typename T>
struct hpx::traits::is_typed_builtin_operation<hpx::parallel::detail::min_of<T>>
  : std::bool_constant<hpx::traits::detail::builtin_operand<T>>
{
};

template <typename T>
struct hpx::traits::is_typed_builtin_operation<hpx::parallel::detail::max_of<T>>
  : std::bool_constant<hpx::traits::detail::builtin_operand<T>>
{
};

// min_of and max_of compare, compare_to compares with its value: on builtin
// types they cost about the bytes of their operands.
template <typename T>
struct hpx::traits::is_memory_bound_builtin_operation<
    hpx::parallel::detail::min_of<T>>
  : std::bool_constant<hpx::traits::detail::builtin_operand<T>>
{
};

template <typename T>
struct hpx::traits::is_memory_bound_builtin_operation<
    hpx::parallel::detail::max_of<T>>
  : std::bool_constant<hpx::traits::detail::builtin_operand<T>>
{
};

template <typename Value>
struct hpx::traits::is_memory_bound_builtin_operation<
    hpx::parallel::detail::compare_to<Value>>
  : std::bool_constant<hpx::traits::detail::builtin_operand<Value>>
{
};

// compare_to compares its argument with its value, which is as fast as
// equal_to called with both.
template <typename Value, typename Arg>
struct hpx::traits::get_task_size_for<hpx::parallel::detail::compare_to<Value>,
    Arg>
{
    static constexpr threads::task_size value =
        get_task_size_for<hpx::parallel::detail::equal_to, Value const&,
            Arg>::value;

    [[nodiscard]] static constexpr threads::task_size call(
        hpx::parallel::detail::compare_to<Value> const&) noexcept
    {
        return value;
    }
};

namespace hpx::ranges {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT using equal_to = hpx::parallel::detail::equal_to;
    HPX_CXX_CORE_EXPORT using not_equal_to =
        hpx::parallel::detail::not_equal_to;
    HPX_CXX_CORE_EXPORT using less = hpx::parallel::detail::less;
    HPX_CXX_CORE_EXPORT using greater = hpx::parallel::detail::greater;
    HPX_CXX_CORE_EXPORT using greater_equal =
        hpx::parallel::detail::greater_equal;
    HPX_CXX_CORE_EXPORT using less_equal = hpx::parallel::detail::less_equal;
}    // namespace hpx::ranges
