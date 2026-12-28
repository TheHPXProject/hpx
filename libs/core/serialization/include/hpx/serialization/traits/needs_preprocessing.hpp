//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/access.hpp>
#include <hpx/serialization/serialization_fwd.hpp>
#include <hpx/serialization/traits/brace_initializable_traits.hpp>

#if !defined(HPX_HAVE_CXX26_REFLECTION)
#include <hpx/serialization/detail/struct_members.hpp>
#endif

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#if defined(HPX_HAVE_CXX26_REFLECTION)
#include <meta>
#endif
#endif

namespace hpx::traits {

    // Customization point: whether saving an object of type T may need the
    // preprocessing pass of an archive, the first of the two passes over a
    // parcel: a managed id_type, a future that isn't ready, a task_group, or
    // data a device conduit moves call defer_to_preprocessing() when they are
    // saved. A parcel whose action arguments answer false is encoded in one
    // pass (see output_archive's optimistic save); if the answer is wrong,
    // the optimistic save gives up and the parcel takes both passes.
    //
    // The answer follows the branches of hpx::serialization::access::serialize:
    // types with a serialize function of their own (member or free, the
    // standard containers included) answer true unless specialized, bitwise
    // serializable and empty types false, structs serialized member by member
    // (brace-initializable structs, or C++26 reflection) false if none of
    // their members and bases answers true. Specialize it as false for a type
    // whose saving never calls defer_to_preprocessing(). (The template is
    // declared in serialization_fwd.hpp.)

    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr bool needs_preprocessing_v = needs_preprocessing<
        std::remove_cv_t<std::remove_reference_t<T>>>::value;

    namespace detail {

        // whether any of the types answers true
        template <typename... Ts>
        inline constexpr bool any_needs_preprocessing_v =
            (needs_preprocessing_v<Ts> || ...);

        // the members of a tuple of references (see struct_members)
        template <typename Tuple>
        struct members_need_preprocessing;

        // the type of the tuple struct_members passes on (only declared:
        // used in unevaluated operands)
        struct members_tuple
        {
            template <typename Tuple>
            std::decay_t<Tuple> operator()(Tuple&&) const;
        };

        template <typename... Ts>
        struct members_need_preprocessing<std::tuple<Ts...>>
          : std::bool_constant<any_needs_preprocessing_v<Ts...>>
        {
        };

#if defined(HPX_HAVE_CXX26_REFLECTION)
        // the bases and non-static data members, as refl_serialize saves them
        template <typename T>
        consteval bool reflected_members_need_preprocessing()
        {
            constexpr auto ctx = std::meta::access_context::unchecked();

            bool result = false;
            template for (constexpr auto base :
                std::define_static_array(std::meta::bases_of(^^T, ctx)))
            {
                result = result ||
                    needs_preprocessing_v<typename[:std::meta::type_of(base):]>;
            }
            template for (constexpr auto member : std::define_static_array(
                              std::meta::nonstatic_data_members_of(^^T, ctx)))
            {
                result = result ||
                    needs_preprocessing_v<
                        typename[:std::meta::type_of(member):]>;
            }
            return result;
        }
#endif

        // from the way access::serialize takes for T
        template <typename T>
        constexpr bool needs_preprocessing_by_default() noexcept
        {
            using serialization::detail::serialize_method;
            constexpr serialize_method method =
                serialization::access::serialize_method_of<T>();

            if constexpr (method == serialize_method::empty ||
                method == serialize_method::bitwise)
            {
                return false;
            }
            else if constexpr (method == serialize_method::members)
            {
#if !defined(HPX_HAVE_CXX26_REFLECTION)
                return members_need_preprocessing<
                    decltype(serialization::detail::struct_members(
                        std::declval<T&>(), arity<T>(),
                        members_tuple{}))>::value;
#else
                return reflected_members_need_preprocessing<T>();
#endif
            }
            else
            {
                // a serialize function of its own (for a polymorphic type the
                // type of the object saved is known only at run time), or not
                // serializable at all
                return true;
            }
        }

        // Whether the elements of a container that may hold an incomplete
        // type (std::vector, std::list, std::map, ...) leave the container
        // without the preprocessing pass: only elements that access::serialize
        // saves as bytes (or not at all), and strings. Looking at other element
        // types could instantiate the trait for the type being defined (struct
        // node { std::vector<node> children; }). is_bitwise_serializable is not
        // enough: it is true for a trivially copyable type with a serialize
        // function of its own, which access::serialize calls instead.
        template <typename T>
        struct is_plain_element
          : std::bool_constant<
                serialization::access::serialize_method_of<T>() ==
                    serialization::detail::serialize_method::bitwise ||
                serialization::access::serialize_method_of<T>() ==
                    serialization::detail::serialize_method::empty>
        {
        };

        template <typename Char, typename Traits, typename Allocator>
        struct is_plain_element<std::basic_string<Char, Traits, Allocator>>
          : std::true_type
        {
        };

        template <typename... Ts>
        inline constexpr bool elements_need_preprocessing_v =
            !(is_plain_element<std::remove_cv_t<Ts>>::value && ...);
    }    // namespace detail

    template <typename T, typename Enable>
    struct needs_preprocessing
      : std::bool_constant<detail::needs_preprocessing_by_default<T>()>
    {
    };

    namespace detail {

        // whether the specialization for T answers for a value as well
        // (a static call(T const&)), beyond its answer for the type
        template <typename T, typename Enable = void>
        struct has_needs_preprocessing_call : std::false_type
        {
        };

        template <typename T>
        struct has_needs_preprocessing_call<T,
            std::void_t<decltype(needs_preprocessing<T>::call(
                std::declval<T const&>()))>> : std::true_type
        {
        };

        template <typename T>
        inline constexpr bool has_needs_preprocessing_call_v =
            has_needs_preprocessing_call<
                std::remove_cv_t<std::remove_reference_t<T>>>::value;
    }    // namespace detail

    /// Whether saving the given value may need the preprocessing pass: false
    /// if its type never does (needs_preprocessing_v). Otherwise the
    /// specialization for the type answers for the value if it has a
    /// static call(T const&) (an id_type needs the pass only if it is
    /// managed, a container only if one of its elements does); a
    /// specialization without one answers for its type only, so no
    /// specialization has to add the run-time side.
    HPX_CXX_CORE_EXPORT template <typename T>
    [[nodiscard]] constexpr bool needs_preprocessing_for(T const& t) noexcept
    {
        using type = std::remove_cv_t<std::remove_reference_t<T>>;
        if constexpr (!needs_preprocessing_v<type>)
        {
            return false;
        }
        else if constexpr (detail::has_needs_preprocessing_call_v<type>)
        {
            return needs_preprocessing<type>::call(t);
        }
        else
        {
            return true;
        }
    }

    namespace detail {

        // The answer for the elements [first, last) of a container of Ts, for
        // its call(): one by one if T answers for a value, otherwise for
        // the type T (complete where a container of it is saved, so this is
        // sharper than the container's own answer for its type).
        template <typename T, typename Iterator>
        constexpr bool elements_need_preprocessing_for(
            Iterator first, Iterator last) noexcept
        {
            if constexpr (has_needs_preprocessing_call_v<T>)
            {
                return std::any_of(first, last,
                    [](T const& t) { return needs_preprocessing_for(t); });
            }
            else
            {
                return needs_preprocessing_v<T>;
            }
        }

        // the same for the keys and values of a map
        template <typename Key, typename T, typename Map>
        constexpr bool entries_need_preprocessing_for(Map const& m) noexcept
        {
            if constexpr (has_needs_preprocessing_call_v<Key> ||
                has_needs_preprocessing_call_v<T>)
            {
                return std::any_of(m.begin(), m.end(), [](auto const& entry) {
                    return needs_preprocessing_for(entry.first) ||
                        needs_preprocessing_for(entry.second);
                });
            }
            else
            {
                return any_needs_preprocessing_v<Key, T>;
            }
        }
    }    // namespace detail
}    // namespace hpx::traits
