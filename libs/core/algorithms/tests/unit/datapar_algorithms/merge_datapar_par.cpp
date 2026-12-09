//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::merge with par, which uses the vector kernel where it applies (see
// merge_datapar)

#include "merge_datapar_tests.hpp"

#include <cstddef>
#include <cstdint>

///////////////////////////////////////////////////////////////////////////////
// The chunks of the parallel merge handle a pack of output elements per step
// where the kernel merges them, one otherwise (see merge_elements_per_step_t)
template <typename Policy, typename T, typename Comp = std::less<>>
inline constexpr std::size_t merge_elements_per_step =
    hpx::parallel::detail::merge_elements_per_step_t<
        hpx::parallel::detail::policy_kind_t<Policy>>{}(
        std::type_identity<T*>{}, std::type_identity<T*>{},
        std::type_identity<T*>{}, std::type_identity<Comp>{},
        std::type_identity<hpx::identity>{},
        std::type_identity<hpx::identity>{});

template <typename T>
inline constexpr std::size_t native_lanes =
    hpx::parallel::traits::vector_pack_size_v<
        hpx::parallel::traits::vector_pack_type_t<T>>;

// (the std::simd backend has no kernel, see datapar/merge.hpp)
#if !defined(HPX_HAVE_DATAPAR_STD_SIMD)
static_assert(
    merge_elements_per_step<hpx::execution::simd_policy, std::int32_t> ==
    native_lanes<std::int32_t>);
static_assert(
    merge_elements_per_step<hpx::execution::par_simd_policy, std::uint16_t,
        std::greater<>> == native_lanes<std::uint16_t>);
#endif
#if !defined(HPX_HAVE_DATAPAR_EMULATION) && !defined(HPX_HAVE_DATAPAR_STD_SIMD)
static_assert(
    merge_elements_per_step<hpx::execution::parallel_policy, std::int32_t> ==
    native_lanes<std::int32_t>);
static_assert(
    merge_elements_per_step<hpx::execution::sequenced_policy, std::int64_t> ==
    native_lanes<std::int64_t>);
#endif
// floating point elements and unknown comparators keep the scalar merge
static_assert(
    merge_elements_per_step<hpx::execution::parallel_policy, double> == 1);
static_assert(
    merge_elements_per_step<hpx::execution::simd_policy, double> == 1);
static_assert(merge_elements_per_step<hpx::execution::parallel_policy,
                  std::int32_t, std::less_equal<>> == 1);

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    set_seed(vm);

    using namespace hpx::execution;

    test_merge(par);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return run_merge_tests(argc, argv, hpx_main);
}
