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
#include <hpx/execution/traits/vector_pack_backend.hpp>
#include <hpx/execution/traits/vector_pack_type.hpp>
#endif

#include <cstddef>
#include <string>
#include <type_traits>

#if defined(HPX_HAVE_DATAPAR) || defined(HPX_HAVE_DATAPAR_ARCH)
namespace hpx::execution::detail {

    // registered at startup, see hpx::complete_version()
    namespace {

        // the backends of this build, the default one marked as such
        std::string datapar_backends()
        {
            std::string default_backend = "none";
            std::string additional;

            [[maybe_unused]] auto const add = [&](bool const is_default,
                                                  std::string const& name) {
                if (is_default)
                    default_backend = name;
                else
                    additional += (additional.empty() ? "" : ", ") + name;
            };

#if defined(HPX_HAVE_DATAPAR)
            using default_backend_t =
                hpx::parallel::traits::default_datapar_backend_t;
            namespace backends = hpx::execution::datapar_backend;
#endif
#if defined(_GLIBCXX_RELEASE)
            [[maybe_unused]] std::string const library =
                " (libstdc++ " + std::to_string(_GLIBCXX_RELEASE) + ")";
#else
            [[maybe_unused]] std::string const library;
#endif

#if defined(HPX_HAVE_DATAPAR_EVE)
            add(std::is_same_v<default_backend_t, backends::eve_t>,
#if defined(HPX_DATAPAR_EVE_TAG)
                std::string("EVE ") + HPX_DATAPAR_EVE_TAG);
#else
                "EVE");
#endif
#endif
#if defined(HPX_HAVE_DATAPAR_STD_SIMD)
            add(std::is_same_v<default_backend_t, backends::std_simd_t>,
                "std::simd" + library);
#endif
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
            add(std::is_same_v<default_backend_t,
                    backends::std_experimental_simd_t>,
                "std::experimental::simd" + library);
#endif
#if defined(HPX_HAVE_DATAPAR_SVE)
            add(std::is_same_v<default_backend_t, backends::sve_t>, "SVE");
#endif
#if defined(HPX_HAVE_DATAPAR_RVV)
            add(std::is_same_v<default_backend_t, backends::rvv_t>, "RVV");
#endif
#if defined(HPX_HAVE_DATAPAR_EMULATION)
            add(std::is_same_v<default_backend_t, backends::emulate_t>,
                "emulation");
#endif

            if (additional.empty())
                return default_backend;
            return default_backend + " (default), " + additional;
        }

        std::string datapar_version()
        {
            std::string version = datapar_backends();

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
