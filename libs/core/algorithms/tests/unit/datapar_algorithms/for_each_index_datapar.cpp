//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::experimental::for_each_index with the vectorpack policies: the index
// of the innermost dimension (the last one, the first one for column-major
// mappings) is a pack of consecutive indices, the other indices are scalars.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <iostream>
#include <memory>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// minimal layout mappings (no C++23 <mdspan> needed): row-major, and
// column-major with stride(), which for_each_index detects
template <std::size_t Rank>
struct simple_extents
{
    std::size_t dims_[Rank];

    [[nodiscard]] constexpr std::size_t extent(std::size_t r) const noexcept
    {
        return dims_[r];
    }
};

template <std::size_t Rank>
struct simple_mapping
{
    using index_type = int;
    using extents_type = simple_extents<Rank>;

    extents_type ext_;

    [[nodiscard]] static constexpr std::size_t rank() noexcept
    {
        return Rank;
    }

    [[nodiscard]] constexpr extents_type const& extents() const noexcept
    {
        return ext_;
    }
};

template <std::size_t Rank>
struct simple_mapping_left : simple_mapping<Rank>
{
    [[nodiscard]] constexpr std::size_t stride(std::size_t r) const noexcept
    {
        std::size_t s = 1;
        for (std::size_t i = 0; i != r; ++i)
            s *= this->ext_.extent(i);
        return s;
    }
};

///////////////////////////////////////////////////////////////////////////////
template <typename T>
std::size_t lanes_of(T const& v)
{
    if constexpr (std::is_same_v<T, int>)
        return 1;
    else
        return hpx::parallel::traits::size(v);
}

// (traits::get takes packs as non-const)
template <typename T>
int lane(T v, std::size_t e)
{
    if constexpr (std::is_same_v<T, int>)
        return v;
    else
        return static_cast<int>(hpx::parallel::traits::get(v, e));
}

// Visits every index of a mapping once with ExPolicy: counts the visits of
// each index (row-major position), the widest pack of innermost indices and
// the calls that have more than one pack of indices (the innermost dimension
// is iterated by the vectorpack loop, the others one by one; the remaining
// indices of the innermost dimension may come as scalars, depending on the
// backend's one-lane pack type).
template <typename ExPolicy, typename Mapping>
void test_for_each_index(ExPolicy policy, Mapping const& m)
{
    constexpr std::size_t rank = Mapping::rank();
    constexpr std::size_t expected_lanes =
        hpx::parallel::traits::vector_pack_size_v<
            hpx::parallel::traits::vector_pack_type_t<int,
                hpx::execution::policy_traits<ExPolicy>::num_lanes>>;

    std::size_t total = 1;
    for (std::size_t r = 0; r != rank; ++r)
        total *= m.extents().extent(r);

    std::unique_ptr<std::atomic<int>[]> visits(new std::atomic<int>[total]);
    for (std::size_t i = 0; i != total; ++i)
        visits[i] = 0;

    // the innermost (contiguous) extent: packs of indices need at least
    // expected_lanes of them, shorter ones come as single indices
    std::size_t innermost = m.extents().extent(rank - 1);
    if constexpr (rank >= 2 && requires { m.stride(0); })
    {
        innermost = m.extents().extent(0);
    }
    std::size_t const expected_widest =
        innermost >= expected_lanes ? expected_lanes : 1;

    std::atomic<std::size_t> widest(0);
    std::atomic<std::size_t> wrong_calls(0);

    // chunks of a fixed size, so that with many cores the parts of the
    // rank-1 mapping are still longer than a pack
    hpx::execution::experimental::static_chunk_size const chunk(1000);

    hpx::experimental::for_each_index(policy.with(chunk), m, [&](auto... idx) {
        constexpr std::size_t packs =
            (std::size_t(!std::is_same_v<decltype(idx), int>) + ...);
        if (packs > 1)
        {
            ++wrong_calls;
            return;
        }

        auto const indices = std::make_tuple(idx...);
        std::size_t const lanes = (std::max) ({lanes_of(idx)...});

        for (std::size_t e = 0; e != lanes; ++e)
        {
            std::size_t pos = 0;
            [&]<std::size_t... R>(std::index_sequence<R...>) {
                ((pos = pos * m.extents().extent(R) +
                         static_cast<std::size_t>(
                             lane(std::get<R>(indices), e))),
                    ...);
            }(std::make_index_sequence<rank>{});
            ++visits[pos];
        }

        std::size_t current = widest.load();
        while (lanes > current && !widest.compare_exchange_weak(current, lanes))
        {
        }
    });

    for (std::size_t i = 0; i != total; ++i)
        HPX_TEST_EQ(visits[i].load(), 1);
    HPX_TEST_EQ(wrong_calls.load(), std::size_t(0));
    HPX_TEST_EQ(widest.load(), expected_widest);
}

template <typename ExPolicy>
void test_policy(ExPolicy policy)
{
    // the innermost extents (1003, 37, 41) are longer than the packs of most
    // backends (not of SVE with 2048 bits, 64 lanes of int)
    test_for_each_index(policy, simple_mapping<1>{{{1003}}});
    test_for_each_index(policy, simple_mapping<2>{{{7, 37}}});
    test_for_each_index(policy, simple_mapping<3>{{{3, 5, 41}}});
    test_for_each_index(policy, simple_mapping_left<2>{{{{37, 7}}}});
    test_for_each_index(policy, simple_mapping_left<3>{{{{41, 5, 3}}}});
}

// A rank-1 mapping with indices of type short: the function gets short,
// also for the indices the unrolled scalar loop computes (i + 1, ...).
struct short_mapping : simple_mapping<1>
{
    using index_type = short;
};

struct takes_short
{
    std::atomic<int>* visits;

    void operator()(short i) const
    {
        ++visits[i];
    }
    void operator()(int) const = delete;
};

template <typename ExPolicy>
void test_short_indices(ExPolicy policy)
{
    std::atomic<int> visits[10] = {};
    hpx::experimental::for_each_index(
        policy, short_mapping{{{{10}}}}, takes_short{visits});
    for (auto const& v : visits)
        HPX_TEST_EQ(v.load(), 1);
}

// A row-major mapping without strides: the function only needs to take
// the pack of indices in the last position.
template <typename ExPolicy>
void test_row_major_only(ExPolicy policy)
{
    std::atomic<int> visits(0);
    hpx::experimental::for_each_index(
        policy, simple_mapping<2>{{{7, 37}}}, [&](int, auto const& columns) {
            visits += static_cast<int>(lanes_of(columns));
        });
    HPX_TEST_EQ(visits.load(), 7 * 37);
}

int hpx_main()
{
    using namespace hpx::execution;

    test_policy(simd);
    test_policy(par_simd);
    test_policy(fixed_size_simd<4>);
    test_policy(par_fixed_size_simd<4>);

    test_short_indices(seq);
    test_short_indices(par);

    test_row_major_only(simd);
    test_row_major_only(par_simd);
    test_row_major_only(fixed_size_simd<4>);
    test_row_major_only(par_fixed_size_simd<4>);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
