//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The data-parallel backend and the instruction set HPX was compiled for, for
// hpx::complete_version() (--hpx:version)

#include <hpx/config.hpp>
#include <hpx/modules/config_registry.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>
#include <hpx/execution/traits/vector_pack_type.hpp>
#endif

#include <cstddef>
#include <string>

#if defined(HPX_HAVE_DATAPAR) || defined(HPX_HAVE_DATAPAR_ARCH)
namespace hpx::execution::detail {

    // registered at startup, see hpx::complete_version()
    namespace {

        std::string datapar_backend()
        {
#if defined(HPX_HAVE_DATAPAR_EVE)
#if defined(HPX_DATAPAR_EVE_TAG)
            return std::string("EVE ") + HPX_DATAPAR_EVE_TAG;
#else
            return "EVE";
#endif
#elif defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
#if defined(_GLIBCXX_RELEASE)
            return "std::experimental::simd (libstdc++ " +
                std::to_string(_GLIBCXX_RELEASE) + ")";
#else
            return "std::experimental::simd";
#endif
#elif defined(HPX_HAVE_DATAPAR_STD_SIMD)
#if defined(_GLIBCXX_RELEASE)
            return "std::simd (libstdc++ " + std::to_string(_GLIBCXX_RELEASE) +
                ")";
#else
            return "std::simd";
#endif
#elif defined(HPX_HAVE_DATAPAR_SVE)
            return "SVE";
#elif defined(HPX_HAVE_DATAPAR_RVV)
            return "RVV";
#elif defined(HPX_HAVE_DATAPAR_EMULATION)
            return "emulation";
#else
            return "none";
#endif
        }

        std::string datapar_version()
        {
            std::string version = datapar_backend();

#if defined(HPX_HAVE_DATAPAR_ARCH)
            version += ", instruction set ";
            version += HPX_HAVE_DATAPAR_ARCH;
#endif

#if defined(HPX_HAVE_DATAPAR)
            // the width of the packs of simd and par_simd
            constexpr std::size_t native_bytes =
                hpx::parallel::traits::vector_pack_size_v<
                    hpx::parallel::traits::vector_pack_type_t<float>> *
                sizeof(float);
            version +=
                ", native packs of " + std::to_string(native_bytes) + " bytes";
#endif
            return version;
        }

        config_registry::add_library_version_helper register_datapar_version{
            {"Datapar", &datapar_version}};
    }    // namespace
}    // namespace hpx::execution::detail
#endif
