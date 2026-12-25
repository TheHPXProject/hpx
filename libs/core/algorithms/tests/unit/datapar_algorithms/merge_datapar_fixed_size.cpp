//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::merge with the fixed size simd policies

#include "merge_datapar_tests.hpp"

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    set_seed(vm);

    using namespace hpx::execution;

    test_merge(fixed_size_simd<1>);
    test_merge(fixed_size_simd<4>);
    test_merge(par_fixed_size_simd<8>);
    test_merge(fixed_size_simd<16>(task));

    // the bitonic network needs a power of two lanes, other widths merge
    // with the scalar loop
    static_assert(!hpx::parallel::detail::datapar_merge_applies<
        hpx::execution::fixed_size_simd_policy<6>, int*, int*, int*,
        std::less<>, hpx::identity, hpx::identity>());
    test_merge(fixed_size_simd<6>);

    // packs whose lane count isn't a power of two take the scalar merge (the
    // backends with packs of other widths)
#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION) ||                             \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD) ||                              \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
    test_merge(fixed_size_simd<3>);
    test_merge(par_fixed_size_simd<6>);
#endif

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return run_merge_tests(argc, argv, hpx_main);
}
