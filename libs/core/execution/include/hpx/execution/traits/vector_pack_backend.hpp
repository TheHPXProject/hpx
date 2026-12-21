//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The datapar backends as types, and what each of them can do:
//
//   hpx::execution::datapar_backend::eve, std_simd, std_experimental_simd,
//       sve, rvv, emulate: the tags of the built-in backends (objects of the
//       types eve_t, ...); only the tags of the backends of this build exist
//       (HPX_WITH_DATAPAR_BACKEND and HPX_WITH_DATAPAR_BACKENDS)
//   hpx::parallel::traits::default_datapar_backend_t: the tag of the
//       configured backend (HPX_WITH_DATAPAR_BACKEND), which the policies use
//       that don't name one
//   hpx::parallel::traits::vector_pack_backend_t<Pack>: the tag of the
//       backend of a pack (the configured one for scalars)
//   hpx::parallel::traits::is_datapar_backend<T>: whether T is the tag of a
//       backend
//   hpx::parallel::traits::datapar_backend_traits<Backend>: what the backend
//       with the tag Backend can do
//
// The algorithms ask datapar_backend_traits instead of testing the
// HPX_HAVE_DATAPAR_<backend> macros, and take their scalar path where a
// capability is missing. A backend from outside HPX specializes
// is_datapar_backend and datapar_backend_traits for its own tag; asking about
// a backend that isn't built doesn't compile.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::execution::datapar_backend {

    // the tags of the built-in backends, those of this build
#if defined(HPX_HAVE_DATAPAR_EVE)
    HPX_CXX_CORE_EXPORT struct eve_t
    {
        explicit eve_t() = default;
    };
    HPX_CXX_CORE_EXPORT inline constexpr eve_t eve{};
#endif
#if defined(HPX_HAVE_DATAPAR_STD_SIMD)
    HPX_CXX_CORE_EXPORT struct std_simd_t
    {
        explicit std_simd_t() = default;
    };
    HPX_CXX_CORE_EXPORT inline constexpr std_simd_t std_simd{};
#endif
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
    HPX_CXX_CORE_EXPORT struct std_experimental_simd_t
    {
        explicit std_experimental_simd_t() = default;
    };
    HPX_CXX_CORE_EXPORT inline constexpr std_experimental_simd_t
        std_experimental_simd{};
#endif
#if defined(HPX_HAVE_DATAPAR_SVE)
    HPX_CXX_CORE_EXPORT struct sve_t
    {
        explicit sve_t() = default;
    };
    HPX_CXX_CORE_EXPORT inline constexpr sve_t sve{};
#endif
#if defined(HPX_HAVE_DATAPAR_RVV)
    HPX_CXX_CORE_EXPORT struct rvv_t
    {
        explicit rvv_t() = default;
    };
    HPX_CXX_CORE_EXPORT inline constexpr rvv_t rvv{};
#endif
#if defined(HPX_HAVE_DATAPAR_EMULATION)
    HPX_CXX_CORE_EXPORT struct emulate_t
    {
        explicit emulate_t() = default;
    };
    HPX_CXX_CORE_EXPORT inline constexpr emulate_t emulate{};
#endif
}    // namespace hpx::execution::datapar_backend

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////////
    // the tag of the configured backend (HPX_WITH_DATAPAR_BACKEND)
    HPX_CXX_CORE_EXPORT using default_datapar_backend_t =
#if defined(HPX_HAVE_DATAPAR_DEFAULT_EVE)
        hpx::execution::datapar_backend::eve_t;
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
        hpx::execution::datapar_backend::std_simd_t;
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
        hpx::execution::datapar_backend::emulate_t;
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_SVE)
        hpx::execution::datapar_backend::sve_t;
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
        hpx::execution::datapar_backend::rvv_t;
#else
        hpx::execution::datapar_backend::std_experimental_simd_t;
#endif

    ///////////////////////////////////////////////////////////////////////////
    // Whether T is the tag of a backend. Each built-in backend specializes
    // this for its tag (next to its datapar_backend_traits), and so does a
    // backend from outside HPX.
    HPX_CXX_CORE_EXPORT template <typename T>
    struct is_datapar_backend : std::false_type
    {
    };

    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr bool is_datapar_backend_v = is_datapar_backend<T>::value;

    ///////////////////////////////////////////////////////////////////////////
    // The tag of the backend of Pack. Each backend specializes this for its
    // packs; everything else (the scalars, which are the packs of one lane)
    // belongs to the configured backend.
    HPX_CXX_CORE_EXPORT template <typename Pack, typename Enable = void>
    struct vector_pack_backend
    {
        using type = default_datapar_backend_t;
    };

    HPX_CXX_CORE_EXPORT template <typename Pack>
    using vector_pack_backend_t = vector_pack_backend<Pack>::type;

    ///////////////////////////////////////////////////////////////////////////
    // What the backend with the tag Backend can do. Each built-in backend
    // specializes this for its tag (in detail/<backend>/vector_pack_backend.hpp,
    // only where it is enabled), and so does a backend from outside HPX: a tag
    // without a specialization doesn't compile. A specialization has these
    // members:
    //
    //   static constexpr bool has_fast_pack_operations: the pack operations
    //       are vector instructions. Where they are loops over the lanes (the
    //       emulation), the policies other than the vectorpack ones keep the
    //       scalar loops, which are faster.
    //   static constexpr bool has_fast_interleave: vector_pack_interleave_low
    //       is a shuffle, not built lane by lane with vector_pack_generate
    //       (is_heap's kernel is slower than the scalar loop without one).
    //   static constexpr bool has_bitonic_network: the shuffles the bitonic
    //       networks of datapar/bitonic.hpp use (the sort of short ranges).
    //   template <typename T> static constexpr bool has_packs_of: the backend
    //       has packs of T (an arithmetic type other than bool and long
    //       double). The algorithms run their scalar loops for other types,
    //       with the vectorpack policies as well.
    //   template <typename T> static constexpr bool loads_value_type: the
    //       vector kernels load ranges of T (an arithmetic type other than
    //       bool and long double) as packs.
    //   template <typename T> static constexpr bool stores_value_type: packs
    //       of T are stored to ranges of T.
    //
    // and may have this one:
    //
    //   static constexpr bool fills_with_memset: whether fill and fill_n use
    //       memset instead of packs for values whose bytes are all the same
    //       (true if missing). False for a backend whose packs reach the
    //       memory in a faster way than the processor (an accelerator's).
    HPX_CXX_CORE_EXPORT template <typename Backend>
    struct datapar_backend_traits;

    // Whether fill and fill_n use memset with Backend where it can store the
    // value (see datapar_backend_traits).
    HPX_CXX_CORE_EXPORT template <typename Backend>
    constexpr bool datapar_fills_with_memset() noexcept
    {
        if constexpr (requires {
                          datapar_backend_traits<Backend>::fills_with_memset;
                      })
        {
            return datapar_backend_traits<Backend>::fills_with_memset;
        }
        else
        {
            return true;
        }
    }

    namespace detail {

        // whether T is one of the fixed width integer types (not char, long
        // long, char8_t, ..., where they are distinct types)
        template <typename T>
        inline constexpr bool is_fixed_width_integer_v =
            std::is_same_v<T, std::int8_t> || std::is_same_v<T, std::uint8_t> ||
            std::is_same_v<T, std::int16_t> ||
            std::is_same_v<T, std::uint16_t> ||
            std::is_same_v<T, std::int32_t> ||
            std::is_same_v<T, std::uint32_t> ||
            std::is_same_v<T, std::int64_t> || std::is_same_v<T, std::uint64_t>;

        // whether HPX is compiled for x86
        inline constexpr bool datapar_target_is_x86 =
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) ||             \
    defined(_M_IX86)
            true;
#else
            false;
#endif
    }    // namespace detail
}    // namespace hpx::parallel::traits

// (visible to nvcc as well, which can't compile the libraries of the backends
// but the headers that ask for their capabilities; the packs stay hidden)
#include <hpx/execution/traits/detail/eve/vector_pack_backend.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_backend.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_backend.hpp>

#endif
