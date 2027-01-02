//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::iota with the datapar kernel: the vectorpack policies and the others,
// for element and value types of several widths, unaligned ranges, and
// random access and forward iterators

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <limits>
#include <numeric>
#include <string>
#include <type_traits>
#include <vector>

#include "../algorithms/test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
// The values std::iota assigns: the value is incremented as T and converted
// to the element type.
template <typename Element, typename T>
std::vector<Element> expected_values(std::size_t size, T value)
{
    std::vector<Element> expected(size);
    std::iota(expected.begin(), expected.end(), value);
    return expected;
}

// contiguous_tag: the iterators of the vector (contiguous, the kernel takes
// them), test_iterator with the category of the tag otherwise
struct contiguous_tag
{
};

template <typename IteratorTag, typename Iter>
auto make_iterator(Iter it)
{
    if constexpr (std::is_same_v<IteratorTag, contiguous_tag>)
    {
        return it;
    }
    else
    {
        return test::test_iterator<Iter, IteratorTag>(it);
    }
}

std::vector<std::size_t> const sizes = {0, 1, 3, 37, 1003, 10007};

// ranges starting at the first few elements, so that the kernel starts with
// single elements before the first aligned pack
template <typename Element, typename T, typename ExPolicy, typename IteratorTag>
void test_iota(ExPolicy policy, IteratorTag, T value)
{
    for (std::size_t const size : sizes)
    {
        for (std::size_t offset = 0; offset != 4; ++offset)
        {
            std::vector<Element> c(size + offset, Element(7));
            auto const first = c.begin() + offset;
            hpx::iota(policy, make_iterator<IteratorTag>(first),
                make_iterator<IteratorTag>(c.end()), value);

            std::vector<Element> expected(offset, Element(7));
            auto const values = expected_values<Element>(size, value);
            expected.insert(expected.end(), values.begin(), values.end());
            HPX_TEST(c == expected);
        }
    }
}

template <typename Element, typename T, typename ExPolicy, typename IteratorTag>
void test_iota_async(ExPolicy policy, IteratorTag, T value)
{
    std::vector<Element> c(10007);
    auto f = hpx::iota(policy, make_iterator<IteratorTag>(c.begin()),
        make_iterator<IteratorTag>(c.end()), value);
    f.get();
    HPX_TEST(c == expected_values<Element>(c.size(), value));
}

template <typename Element, typename T, typename IteratorTag>
void test_iota(T value)
{
    using namespace hpx::execution;

    // the policies other than the vectorpack ones take the kernel where the
    // backend has fast pack operations
    test_iota<Element>(seq, IteratorTag(), value);
    test_iota<Element>(par, IteratorTag(), value);

    test_iota<Element>(simd, IteratorTag(), value);
    test_iota<Element>(par_simd, IteratorTag(), value);

    test_iota_async<Element>(par(task), IteratorTag(), value);
    test_iota_async<Element>(simd(task), IteratorTag(), value);
    test_iota_async<Element>(par_simd(task), IteratorTag(), value);

    test_iota<Element>(fixed_size_simd<1>, IteratorTag(), value);
    test_iota<Element>(par_fixed_size_simd<2>, IteratorTag(), value);

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION) ||                             \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
    // packs of 3 and 6 lanes: after the first pack the next ones are not
    // aligned, so the kernel stores them unaligned
    test_iota<Element>(fixed_size_simd<3>, IteratorTag(), value);
    test_iota<Element>(par_fixed_size_simd<6>, IteratorTag(), value);
#endif
}

template <typename Element, typename T>
void test_iota(T value)
{
    test_iota<Element, T, contiguous_tag>(value);
    test_iota<Element, T, std::random_access_iterator_tag>(value);
    test_iota<Element, T, std::forward_iterator_tag>(value);
}

template <typename ExPolicy>
void test_ranges_iota(ExPolicy policy)
{
    for (std::size_t const size : sizes)
    {
        std::vector<int> c(size);
        auto const result = hpx::ranges::iota(policy, c, 10);

        HPX_TEST(c == expected_values<int>(size, 10));
        HPX_TEST(result.out == c.end());
        HPX_TEST_EQ(result.value, 10 + static_cast<int>(size));
    }
}

template <typename ExPolicy>
void test_ranges_iota_async(ExPolicy policy)
{
    std::vector<int> c(10007);
    auto f = hpx::ranges::iota(policy, c, 10);
    auto const result = f.get();

    HPX_TEST(c == expected_values<int>(c.size(), 10));
    HPX_TEST(result.out == c.end());
    HPX_TEST_EQ(result.value, 10 + static_cast<int>(c.size()));
}

int hpx_main()
{
    using namespace hpx::execution;

    test_ranges_iota(simd);
    test_ranges_iota(par_simd);
    test_ranges_iota_async(simd(task));
    test_ranges_iota_async(par_simd(task));

    // the element type, values that wrap around in the narrow types
    test_iota<std::int8_t>(std::int8_t(10));
    test_iota<std::int8_t>(std::int8_t(-100));
    test_iota<std::uint8_t>(std::uint8_t(200));
    test_iota<std::int16_t>(std::int16_t(32000));
    test_iota<std::uint16_t>(std::uint16_t(10));
    test_iota<int>(10);
    test_iota<unsigned int>(4294967000U);
    test_iota<std::int64_t>(std::int64_t(-5000));

    // values wider than the elements (they wrap in the conversion)
    test_iota<std::int8_t>(std::int64_t(1000));
    test_iota<std::uint8_t>(-3);
    test_iota<std::int16_t>(std::uint32_t(65000));

    // signed elements starting at their largest value: the next values wrap
    // in the conversion of the wider value, the kernel must not overflow
    test_iota<int>(std::int64_t((std::numeric_limits<int>::max)()));
    test_iota<std::int8_t>(std::int64_t(127));

    // values narrower than the elements wrap before the conversion: the
    // element-wise loop
    test_iota<int>(std::int8_t(100));
    test_iota<std::int64_t>(std::uint16_t(65000));

    // character types whose unsigned types are distinct types: the
    // element-wise loop
    test_iota<wchar_t>(wchar_t(100));
    test_iota<char16_t>(char16_t(65000));
    test_iota<char32_t>(char32_t(100));

    // elements that aren't integers
    test_iota<double>(10);
    test_iota<float>(std::int8_t(100));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // By default this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
