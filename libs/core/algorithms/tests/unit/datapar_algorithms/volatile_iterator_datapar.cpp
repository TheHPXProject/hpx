//  Copyright (c) 2026 Aryan K. Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace datapar_detail = hpx::parallel::util::detail;

static_assert(datapar_detail::iterator_datapar_compatible_v<int*>);
static_assert(datapar_detail::iterator_datapar_compatible_v<int const*>);
static_assert(!datapar_detail::iterator_datapar_compatible_v<int volatile*>);
static_assert(
    !datapar_detail::iterator_datapar_compatible_v<int const volatile*>);
static_assert(!datapar_detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<int*, int volatile*>>);

void test_volatile_copy()
{
    int source[] = {1, 2, 3, 4, 5, 6, 7, 8};
    int destination[8] = {};
    int destination2[8] = {};
    int destination3[8] = {};
    int volatile* first = source;
    int volatile* last = first + 8;
    int volatile* out = destination;

    auto result = hpx::copy(hpx::execution::simd, first, last, out);
    HPX_TEST_EQ(result - out, std::ptrdiff_t(8));

    int const volatile* const_first = source;
    auto result2 = hpx::copy(
        hpx::execution::par_simd, const_first, const_first + 8, destination2);
    HPX_TEST_EQ(result2 - destination2, std::ptrdiff_t(8));

    int volatile* out3 = destination3;
    auto result3 = hpx::copy(hpx::execution::simd, source, source + 8, out3);
    HPX_TEST_EQ(result3 - out3, std::ptrdiff_t(8));

    for (std::size_t i = 0; i != 8; ++i)
    {
        HPX_TEST_EQ(destination[i], source[i]);
        HPX_TEST_EQ(destination2[i], source[i]);
        HPX_TEST_EQ(destination3[i], source[i]);
    }
}

void test_volatile_for_each()
{
    int values[] = {1, 2, 3, 4, 5, 6, 7, 8};
    int volatile* first = values;

    hpx::for_each(hpx::execution::simd, first, first + 8,
        [](auto& value) { value = value + 1; });
    hpx::for_each(hpx::execution::par_simd, first, first + 8,
        [](auto& value) { value = value + 1; });

    for (std::size_t i = 0; i != 8; ++i)
    {
        HPX_TEST_EQ(values[i], static_cast<int>(i + 3));
    }
}

int hpx_main()
{
    test_volatile_copy();
    test_volatile_for_each();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
