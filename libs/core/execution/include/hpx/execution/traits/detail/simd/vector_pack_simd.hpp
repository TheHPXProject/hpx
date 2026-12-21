//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)

#include <cstddef>

#if defined(HPX_HAVE_DATAPAR_EMULATION)
#include <hpx/experimental/emulate_simd.hpp>

namespace hpx::datapar::emulate {

    HPX_CXX_CORE_EXPORT template <typename Vector, typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto set(
        Vector& vec, std::size_t const index, T val) noexcept
    {
        vec.set(static_cast<int>(index), val);
    }

    HPX_CXX_CORE_EXPORT using simd_abi::native;
    HPX_CXX_CORE_EXPORT using simd_abi::max_fixed_size;
}    // namespace hpx::datapar::emulate

#endif

#if defined(HPX_HAVE_DATAPAR_RVV)
#include <rvv/rvv.hpp>

namespace hpx::datapar::rvv {

    HPX_CXX_CORE_EXPORT using namespace ::rvv::experimental;

    HPX_CXX_CORE_EXPORT template <typename Vector, typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto set(
        Vector& vec, std::size_t const index, T val) noexcept
    {
        vec.set(index, val);
    }

    HPX_CXX_CORE_EXPORT using simd_abi::native;
    HPX_CXX_CORE_EXPORT using simd_abi::max_fixed_size;
}    // namespace hpx::datapar::rvv

#endif

#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <experimental/simd>
#endif

namespace hpx::datapar::std_experimental {

    HPX_CXX_CORE_EXPORT using std::experimental::fixed_size_simd;
    HPX_CXX_CORE_EXPORT using std::experimental::is_simd_mask_v;
    HPX_CXX_CORE_EXPORT using std::experimental::is_simd_v;
    HPX_CXX_CORE_EXPORT using std::experimental::native_simd;
    HPX_CXX_CORE_EXPORT using std::experimental::simd;
    HPX_CXX_CORE_EXPORT using std::experimental::simd_mask;

    HPX_CXX_CORE_EXPORT using std::experimental::simd_abi::native;
    HPX_CXX_CORE_EXPORT using std::experimental::simd_abi::max_fixed_size;

    HPX_CXX_CORE_EXPORT using std::experimental::memory_alignment_v;
    HPX_CXX_CORE_EXPORT using std::experimental::element_aligned;
    HPX_CXX_CORE_EXPORT using std::experimental::vector_aligned;

    HPX_CXX_CORE_EXPORT using std::experimental::all_of;
    HPX_CXX_CORE_EXPORT using std::experimental::any_of;
    HPX_CXX_CORE_EXPORT using std::experimental::find_first_set;
    HPX_CXX_CORE_EXPORT using std::experimental::none_of;
    HPX_CXX_CORE_EXPORT using std::experimental::popcount;
    HPX_CXX_CORE_EXPORT using std::experimental::reduce;

    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto choose(
        std::experimental::simd_mask<T, Abi> msk,
        std::experimental::simd<T, Abi> v_true,
        std::experimental::simd<T, Abi> v_false) noexcept
    {
#if defined(HPX_GCC_VERSION)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wuninitialized"
#endif

        std::experimental::simd<T, Abi> v;
        where(msk, v) = v_true;
        where(!msk, v) = v_false;

#if defined(HPX_GCC_VERSION)
#pragma GCC diagnostic pop
#endif
        return v;
    }

    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE void mask_assign(
        std::experimental::simd_mask<T, Abi> msk,
        std::experimental::simd<T, Abi>& v,
        std::experimental::simd<T, Abi> val) noexcept
    {
        where(msk, v) = val;
    }

    HPX_CXX_CORE_EXPORT template <typename Vector, typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto set(
        Vector& vec, std::size_t index, T val) noexcept
    {
        vec[index] = val;
    }
}    // namespace hpx::datapar::std_experimental
#endif

#if defined(HPX_HAVE_DATAPAR_SVE)
#include <sve/sve.hpp>

namespace hpx::datapar::sve {

    HPX_CXX_CORE_EXPORT using namespace ::sve::experimental;
    HPX_CXX_CORE_EXPORT using simd_abi::native;
    HPX_CXX_CORE_EXPORT using simd_abi::max_fixed_size;

    HPX_CXX_CORE_EXPORT template <typename Vector, typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto set(
        Vector& vec, std::size_t index, T val) noexcept
    {
        vec.set(index, val);
    }
}    // namespace hpx::datapar::sve

#endif

namespace hpx::parallel::traits::detail {

    // The provider of std::experimental::simd's interface the traits in this
    // directory use: the emulation, the SVE library, the RVV library or
    // libstdc++.
#if defined(HPX_HAVE_DATAPAR_EMULATION)
    namespace ts_simd = hpx::datapar::emulate;
#elif defined(HPX_HAVE_DATAPAR_SVE)
    namespace ts_simd = hpx::datapar::sve;
#elif defined(HPX_HAVE_DATAPAR_RVV)
    namespace ts_simd = hpx::datapar::rvv;
#else
    namespace ts_simd = hpx::datapar::std_experimental;
#endif

    // Whether T is a pack of this backend (every simd<T, Abi>: native_simd<T>
    // and fixed_size_simd<T, N> are aliases of it): the traits of the other
    // backends don't take them.
    template <typename T>
    inline constexpr bool is_ts_simd_pack_v = false;

    template <typename T, typename Abi>
    inline constexpr bool is_ts_simd_pack_v<ts_simd::simd<T, Abi>> = true;

    // Whether Mask is a simd_mask of this backend
    template <typename Mask>
    inline constexpr bool is_ts_simd_mask_v = ts_simd::is_simd_mask_v<Mask>;
}    // namespace hpx::parallel::traits::detail

// the names of hpx::datapar::experimental, for the code using HPX: those of
// the configured backend
namespace hpx::datapar::experimental {

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
    HPX_CXX_CORE_EXPORT using namespace hpx::datapar::emulate;
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_SVE)
    HPX_CXX_CORE_EXPORT using namespace hpx::datapar::sve;
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
    HPX_CXX_CORE_EXPORT using namespace hpx::datapar::rvv;
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD)
    HPX_CXX_CORE_EXPORT using namespace hpx::datapar::std_experimental;
#endif
}    // namespace hpx::datapar::experimental

#endif
