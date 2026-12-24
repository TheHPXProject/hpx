//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::reverse with the datapar kernel: the vectorpack policies and the
// others, for element types of several widths, ranges of odd and even sizes
// that start at different offsets from the alignment of a pack, and random
// access and bidirectional iterators

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <numeric>
#include <string>
#include <type_traits>
#include <vector>

#include "../algorithms/test_utils.hpp"

namespace detail = hpx::parallel::detail;

///////////////////////////////////////////////////////////////////////////////
// which ranges the kernel takes
using simd_policy = std::decay_t<decltype(hpx::execution::simd)>;

static_assert(
    detail::datapar_reverse_applies<simd_policy, std::vector<int>::iterator>());
static_assert(detail::datapar_reverse_applies<simd_policy, double*>());

// not for volatile elements, ranges that aren't contiguous, or types that
// aren't arithmetic
static_assert(!detail::datapar_reverse_applies<simd_policy, int volatile*>());
static_assert(
    !detail::datapar_reverse_applies<simd_policy, std::deque<int>::iterator>());

struct element
{
    int value;
};
static_assert(!detail::datapar_reverse_applies<simd_policy, element*>());

///////////////////////////////////////////////////////////////////////////////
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

// odd and even sizes, around multiples of the pack sizes and above
std::vector<std::size_t> const sizes = {
    0, 1, 2, 3, 37, 64, 65, 66, 1003, 1004, 10007};

// the range: 0, 1, 2, ... (wrapping in the narrow types), behind offset
// elements and before two elements that stay as they are
template <typename T>
std::vector<T> make_range(std::size_t offset, std::size_t size)
{
    std::vector<T> c(offset + size + 2, T(7));
    std::iota(
        c.begin() + static_cast<std::ptrdiff_t>(offset), c.end() - 2, T(0));
    return c;
}

template <typename T, typename ExPolicy, typename IteratorTag>
void test_reverse(ExPolicy policy, IteratorTag)
{
    for (std::size_t const size : sizes)
    {
        for (std::size_t offset = 0; offset != 4; ++offset)
        {
            auto c = make_range<T>(offset, size);
            auto expected = make_range<T>(offset, size);
            auto const first = c.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const last = c.end() - 2;
            std::reverse(expected.begin() + static_cast<std::ptrdiff_t>(offset),
                expected.end() - 2);

            hpx::reverse(policy, make_iterator<IteratorTag>(first),
                make_iterator<IteratorTag>(last));
            HPX_TEST(c == expected);

            // the ranges overload returns the end of the range
            auto const result =
                hpx::ranges::reverse(policy, make_iterator<IteratorTag>(first),
                    make_iterator<IteratorTag>(last));
            HPX_TEST(result == make_iterator<IteratorTag>(last));
            HPX_TEST(c == make_range<T>(offset, size));
        }
    }
}

template <typename T, typename ExPolicy, typename IteratorTag>
void test_reverse_async(ExPolicy policy, IteratorTag)
{
    std::size_t const size = 10007;
    auto c = make_range<T>(1, size);
    auto expected = make_range<T>(1, size);
    std::reverse(expected.begin() + 1, expected.end() - 2);

    auto f = hpx::reverse(policy, make_iterator<IteratorTag>(c.begin() + 1),
        make_iterator<IteratorTag>(c.end() - 2));
    f.get();
    HPX_TEST(c == expected);
}

template <typename T, typename IteratorTag>
void test_reverse()
{
    using namespace hpx::execution;

    // the policies other than the vectorpack ones take the kernel where the
    // backend has fast pack operations
    test_reverse<T>(seq, IteratorTag());
    test_reverse<T>(par, IteratorTag());
    test_reverse<T>(simd, IteratorTag());
    test_reverse<T>(par_simd, IteratorTag());

    test_reverse_async<T>(par(task), IteratorTag());
    test_reverse_async<T>(simd(task), IteratorTag());
    test_reverse_async<T>(par_simd(task), IteratorTag());

    test_reverse<T>(fixed_size_simd<1>, IteratorTag());
    test_reverse<T>(par_fixed_size_simd<2>, IteratorTag());

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION) ||                             \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
    // packs of 3 and 6 lanes: after the first pack the next ones are not
    // aligned, so the kernel loads and stores them unaligned
    test_reverse<T>(fixed_size_simd<3>, IteratorTag());
    test_reverse<T>(par_fixed_size_simd<6>, IteratorTag());
#endif
}

template <typename T>
void test_reverse()
{
    test_reverse<T, contiguous_tag>();
    test_reverse<T, std::random_access_iterator_tag>();
    test_reverse<T, std::bidirectional_iterator_tag>();
}

int hpx_main()
{
    test_reverse<std::int8_t>();
    test_reverse<std::uint8_t>();
    test_reverse<std::int16_t>();
    test_reverse<int>();
    test_reverse<std::uint32_t>();
    test_reverse<std::int64_t>();
    test_reverse<float>();
    test_reverse<double>();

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
