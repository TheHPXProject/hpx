//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Whether assigning through a reference to an element may write memory
    // other elements share: Reference is a proxy for a bool, as the references
    // of std::vector<bool> are, or a tuple that has one (a zip iterator's). An
    // iterator that returns such a proxy from a function (that of a transform
    // view) has the proxy as its value type as well. A const std::vector<bool>
    // can't be written, its references are plain bools.
    HPX_CXX_CORE_EXPORT template <typename Reference, typename Value>
    struct is_shared_element
      : std::bool_constant<std::is_class_v<Reference> &&
            std::is_assignable_v<Reference, bool> &&
            (std::is_same_v<Value, bool> ||
                (std::is_same_v<Value, Reference> &&
                    std::is_convertible_v<Reference, bool>) )>
    {
    };

    template <typename... References, typename... Values>
        requires(sizeof...(References) == sizeof...(Values))
    struct is_shared_element<hpx::tuple<References...>, hpx::tuple<Values...>>
      : std::bool_constant<(
            is_shared_element<References, Values>::value || ...)>
    {
    };

    // Whether T is an iterator whose elements share memory; false for all
    // other types.
    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr bool has_shared_elements_v = false;

    template <typename T>
        requires(std::input_iterator<T>)
    inline constexpr bool has_shared_elements_v<T> =
        is_shared_element<std::iter_reference_t<T>,
            std::iter_value_t<T>>::value;

    ///////////////////////////////////////////////////////////////////////////
    // The elements a parallel algorithm writes
    HPX_CXX_CORE_EXPORT enum class written_elements : std::uint8_t {
        outputs,     // those of the output iterators in its result type; none
                     // if the result has no output iterators
        result,      // the same, or those of the iterator it returns
        arguments    // those of all iterators it is called with
    };

    // Whether the output iterators in the type of a result have elements that
    // share memory
    HPX_CXX_CORE_EXPORT template <typename Result>
    inline constexpr bool has_shared_outputs_v = false;

    template <typename In, typename Out>
    inline constexpr bool has_shared_outputs_v<util::in_out_result<In, Out>> =
        has_shared_elements_v<Out>;

    template <typename In1, typename In2, typename Out>
    inline constexpr bool
        has_shared_outputs_v<util::in_in_out_result<In1, In2, Out>> =
            has_shared_elements_v<Out>;

    // (the result of partition_copy)
    template <typename In, typename Out1, typename Out2>
    inline constexpr bool has_shared_outputs_v<hpx::tuple<In, Out1, Out2>> =
        has_shared_elements_v<Out1> || has_shared_elements_v<Out2>;

    // Whether an algorithm with results of type Result writes elements that
    // share memory when it is called with arguments of the types Args
    HPX_CXX_CORE_EXPORT template <written_elements Writes, typename Result,
        typename... Args>
    inline constexpr bool writes_shared_memory_v =
        Writes == written_elements::arguments ?
        (has_shared_elements_v<Args> || ...) :
        has_shared_outputs_v<Result> ||
            (Writes == written_elements::result &&
                has_shared_elements_v<Result>);
}    // namespace hpx::parallel::detail
