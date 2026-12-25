//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// count and count_if with the vectorpack policies give the results of the
// standard algorithms for all sizes around the widths of the packs and for
// every position of the first element, whether they count in packs (see
// hpx::parallel::traits::vector_pack_counter) or not.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <list>
#include <numeric>
#include <vector>

namespace ex = hpx::execution;

// accepts elements and packs
template <typename T>
struct less_than
{
    T limit;

    template <typename V>
    auto operator()(V const& v) const
    {
        return v < V(limit);
    }
};

struct twice
{
    template <typename V>
    V operator()(V const& v) const
    {
        return V(v + v);
    }
};

template <typename T>
std::vector<T> make_data(std::size_t const size)
{
    std::vector<T> data(size);
    std::size_t i = 0;
    std::ranges::generate(data, [&i] { return static_cast<T>((i++ * 7) % 5); });
    return data;
}

template <typename Policy, typename T>
void test_range(Policy const& policy, T const* first, T const* last)
{
    T const value = static_cast<T>(3);

    HPX_TEST_EQ(
        hpx::count(policy, first, last, value), std::count(first, last, value));
    HPX_TEST_EQ(hpx::count_if(policy, first, last, less_than<T>{value}),
        std::count_if(first, last, less_than<T>{value}));
    HPX_TEST_EQ(hpx::ranges::count_if(
                    policy, first, last, less_than<T>{value}, twice{}),
        std::ranges::count_if(first, last, less_than<T>{value}, twice{}));
}

template <typename T>
void test_type()
{
    std::vector<T> const data = make_data<T>(1200);

    // all sizes up to a few times the number of lanes of four packs, with the
    // first element at different positions in a pack
    for (std::size_t offset = 0; offset != 5; ++offset)
    {
        T const* const first = data.data() + offset;
        for (std::size_t size = 0; size != 150; ++size)
        {
            test_range(ex::simd, first, first + size);
        }
        for (std::size_t const size : {255, 256, 257, 1000, 1191})
        {
            test_range(ex::simd, first, first + size);
            test_range(ex::par_simd, first, first + size);
        }
    }
}

// packs of other widths than the native one
void test_fixed_size()
{
    std::vector<float> const data = make_data<float>(1003);
    float const* const first = data.data();

    test_range(ex::fixed_size_simd<4>, first, first + data.size());
    test_range(ex::fixed_size_simd<8>, first, first + data.size());
    test_range(ex::par_fixed_size_simd<4>, first, first + data.size());
}

// more elements than the lanes can count before they are added up
void test_large()
{
    std::size_t const size = (std::size_t(1) << 24) + 1001;
    std::vector<float> const data(size, 1.0f);

    HPX_TEST_EQ(hpx::count(ex::simd, data.begin(), data.end(), 1.0f),
        static_cast<std::ptrdiff_t>(size));
    HPX_TEST_EQ(hpx::count(ex::par_simd, data.begin(), data.end(), 1.0f),
        static_cast<std::ptrdiff_t>(size));
}

// the calls that can't count in packs
void test_other_ranges()
{
    std::vector<int> const data = make_data<int>(1003);
    std::list<int> const list(data.begin(), data.end());

    auto const expected = std::count(data.begin(), data.end(), 3);
    HPX_TEST_EQ(hpx::count(ex::simd, list.begin(), list.end(), 3), expected);
    HPX_TEST_EQ(hpx::count(ex::seq, data.begin(), data.end(), 3), expected);
    HPX_TEST_EQ(hpx::count(ex::par, data.begin(), data.end(), 3), expected);
    HPX_TEST_EQ(hpx::count(data.begin(), data.end(), 3), expected);
    HPX_TEST_EQ(hpx::count(ex::simd, data.rbegin(), data.rend(), 3), expected);
}

// the mask of each pack is added to the count of each lane
template <typename T>
void test_counter()
{
    namespace traits = hpx::parallel::traits;

    using pack = traits::vector_pack_type_t<T, 0>;
    using counter = traits::vector_pack_counter<pack>;
    constexpr std::size_t lanes = traits::vector_pack_size_v<pack>;

    static_assert(counter::is_fast);

    std::vector<T> data(lanes);
    std::iota(data.begin(), data.end(), T(0));
    T const* position = data.data();
    pack const lane = traits::vector_pack_load<pack, T>::unaligned(position);

    typename counter::type counts(
        static_cast<typename counter::type::value_type>(0));
    HPX_TEST_EQ(counter::total(counts), std::size_t(0));

    counts = counter::add(counts, lane < pack(T(1)));
    HPX_TEST_EQ(counter::total(counts), std::size_t(1));

    counts = counter::add(counts, lane < pack(static_cast<T>(lanes)));
    HPX_TEST_EQ(counter::total(counts), lanes + 1);
    HPX_TEST_EQ(
        static_cast<std::size_t>(traits::get(counts, 0)), std::size_t(2));
}

int hpx_main()
{
    test_type<float>();
    test_type<double>();
    test_type<std::int8_t>();
    test_type<std::uint16_t>();
    test_type<int>();
    test_type<std::uint32_t>();
    test_type<std::int64_t>();
    test_type<std::uint64_t>();

    test_fixed_size();
    test_large();
    test_other_ranges();

    test_counter<float>();
    test_counter<double>();
    test_counter<int>();
    test_counter<std::uint64_t>();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
