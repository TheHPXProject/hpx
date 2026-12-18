//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Operations of the simd emulation that no algorithm uses

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EMULATION)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>

namespace datapar = hpx::datapar::experimental;

template <typename V>
void test_fma()
{
    using T = typename V::value_type;

    // the product is not rounded before the addition: (1 + e)^2 - (1 + 2e)
    // is e^2, and zero if it is computed in two steps
    T const e = std::numeric_limits<T>::epsilon();
    V a(T(1) + e);
    V z(-(T(1) + 2 * e));

    // the other lanes hold different values
    for (std::size_t i = 1; i != V::size(); ++i)
    {
        a.set(i, static_cast<T>(i));
        z.set(i, static_cast<T>(10 * i));
    }

    V const result = fma(a, a, z);

    HPX_TEST_EQ(result[0], e * e);
    for (std::size_t i = 1; i != V::size(); ++i)
    {
        HPX_TEST_EQ(result[i], static_cast<T>(i * i + 10 * i));
    }
}

template <typename V>
void test_mask_xor()
{
    using mask_type = typename V::mask_type;

    // all four combinations of two values
    mask_type x, y;
    for (std::size_t i = 0; i != mask_type::size(); ++i)
    {
        x.set(i, (i & 1) != 0);
        y.set(i, (i & 2) != 0);
    }

    mask_type const result = x ^ y;

    mask_type assigned = x;
    assigned ^= y;

    for (std::size_t i = 0; i != mask_type::size(); ++i)
    {
        HPX_TEST_EQ(result[i], x[i] != y[i]);
        HPX_TEST_EQ(assigned[i], x[i] != y[i]);
    }
}

int main()
{
    test_fma<datapar::native_simd<float>>();
    test_fma<datapar::native_simd<double>>();
    test_fma<datapar::fixed_size_simd<double, 8>>();

    test_mask_xor<datapar::native_simd<float>>();
    test_mask_xor<datapar::native_simd<double>>();
    test_mask_xor<datapar::native_simd<std::int32_t>>();
    test_mask_xor<datapar::fixed_size_simd<std::int32_t, 4>>();

    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
