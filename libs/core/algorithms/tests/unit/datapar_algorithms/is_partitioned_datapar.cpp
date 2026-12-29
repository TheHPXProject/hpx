//  Copyright (c) 2026 Aryan K. Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <deque>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace traits = hpx::parallel::traits;

constexpr std::size_t lanes =
    traits::vector_pack_size_v<traits::vector_pack_type_t<int>>;

struct pack_predicate
{
    std::atomic<std::size_t>* pack_calls;

    template <typename T>
    auto operator()(T const& value) const
    {
        if constexpr (!std::is_arithmetic_v<T>)
            ++*pack_calls;
        return value < 1;
    }
};

void test_simd_boundaries()
{
    for (std::size_t size = 0; size != 3 * lanes + 4; ++size)
    {
        for (std::size_t cut = 0; cut <= size; ++cut)
        {
            std::vector<int> values(size, 1);
            std::fill_n(values.begin(), cut, 0);

            auto first = values.cbegin();
            std::atomic<std::size_t> pack_calls(0);
            HPX_TEST(hpx::is_partitioned(hpx::execution::simd, first,
                first + size, pack_predicate{&pack_calls}));
            // up to lanes - 1 single elements reach the alignment of a pack
            if (size >= 2 * lanes - 1 && lanes > 1)
                HPX_TEST_LT(std::size_t(0), pack_calls.load());

            for (std::size_t bad = cut + 1; bad < size; ++bad)
            {
                values[bad] = 0;
                HPX_TEST(!hpx::is_partitioned(hpx::execution::simd, first,
                    first + size, pack_predicate{&pack_calls}));
                values[bad] = 1;
            }
        }
    }
}

void test_parallel_and_tasks()
{
    std::vector<int> values(10007, 1);
    std::fill_n(values.begin(), 5003, 0);

    std::atomic<std::size_t> pack_calls(0);
    HPX_TEST(hpx::is_partitioned(hpx::execution::par_simd, values.begin(),
        values.end(), pack_predicate{&pack_calls}));
    if (lanes > 1)
        HPX_TEST_LT(std::size_t(0), pack_calls.load());

    HPX_TEST(hpx::is_partitioned(hpx::execution::simd(hpx::execution::task),
        values.begin(), values.end(), pack_predicate{&pack_calls})
            .get());
    HPX_TEST(hpx::is_partitioned(hpx::execution::par_simd(hpx::execution::task),
        values.begin(), values.end(), pack_predicate{&pack_calls})
            .get());

    for (std::size_t bad :
        {std::size_t(5004), std::size_t(8000), values.size() - 1})
    {
        values[bad] = 0;
        HPX_TEST(!hpx::is_partitioned(hpx::execution::par_simd, values.begin(),
            values.end(), pack_predicate{&pack_calls}));
        HPX_TEST(
            !hpx::is_partitioned(hpx::execution::par_simd(hpx::execution::task),
                values.begin(), values.end(), pack_predicate{&pack_calls})
                .get());
        values[bad] = 1;
    }

    for (std::size_t cut : {std::size_t(0), std::size_t(1), lanes - 1, lanes,
             values.size() / 4 - 1, values.size() / 4, values.size() / 2,
             values.size() / 2 + 1, values.size() - 1, values.size()})
    {
        std::fill(values.begin(), values.end(), 1);
        std::fill_n(values.begin(), cut, 0);
        HPX_TEST(hpx::is_partitioned(hpx::execution::par_simd, values.begin(),
            values.end(), pack_predicate{&pack_calls}));

        if (cut + 1 < values.size())
        {
            values[cut + 1] = 0;
            HPX_TEST(!hpx::is_partitioned(hpx::execution::par_simd,
                values.begin(), values.end(), pack_predicate{&pack_calls}));
        }
    }
}

void test_scalar_fallbacks()
{
    std::vector<int> values = {0, 0, 0, 1, 1, 1};
    auto const scalar_pred = [](int value) { return value < 1; };
    HPX_TEST(hpx::is_partitioned(
        hpx::execution::simd, values.begin(), values.end(), scalar_pred));
    HPX_TEST(hpx::is_partitioned(
        hpx::execution::par_simd, values.begin(), values.end(), scalar_pred));

    std::deque<int> noncontiguous(values.begin(), values.end());
    HPX_TEST(hpx::is_partitioned(hpx::execution::simd, noncontiguous.begin(),
        noncontiguous.end(), scalar_pred));
    HPX_TEST(hpx::is_partitioned(hpx::execution::par_simd,
        noncontiguous.begin(), noncontiguous.end(), scalar_pred));
    HPX_TEST(hpx::is_partitioned(hpx::execution::unseq, noncontiguous.begin(),
        noncontiguous.end(), scalar_pred));
    HPX_TEST(hpx::is_partitioned(hpx::execution::par_unseq,
        noncontiguous.begin(), noncontiguous.end(), scalar_pred));

    int volatile* first = values.data();
    HPX_TEST(hpx::is_partitioned(
        hpx::execution::simd, first, first + values.size(), scalar_pred));
    HPX_TEST(hpx::is_partitioned(
        hpx::execution::par_simd, first, first + values.size(), scalar_pred));
    std::atomic<std::size_t> pack_calls(0);
    HPX_TEST(hpx::is_partitioned(hpx::execution::simd, first,
        first + values.size(), pack_predicate{&pack_calls}));
    HPX_TEST(hpx::is_partitioned(hpx::execution::par_simd, first,
        first + values.size(), pack_predicate{&pack_calls}));
    HPX_TEST_EQ(pack_calls.load(), std::size_t(0));

    values[4] = 0;
    HPX_TEST(!hpx::is_partitioned(
        hpx::execution::simd, values.begin(), values.end(), scalar_pred));
    HPX_TEST(!hpx::is_partitioned(
        hpx::execution::par_simd, values.begin(), values.end(), scalar_pred));
}

struct record
{
    int key;
};

struct mutable_scalar_projection
{
    int operator()(int& value) const
    {
        return value;
    }

    template <typename T>
        requires(!std::is_arithmetic_v<T>)
    T operator()(T const& values) const
    {
        return values;
    }
};

void test_ranges_and_projection()
{
    std::vector<int> values = {0, 0, 1, 1};
    HPX_TEST(hpx::ranges::is_partitioned(hpx::execution::simd,
        std::span<int>(values), [](int value) { return value < 1; }));

    std::atomic<std::size_t> pack_calls(0);
    std::vector<int> many_values(10007, 1);
    std::fill_n(many_values.begin(), 5003, 0);
    auto const pred = pack_predicate{&pack_calls};
    HPX_TEST(hpx::ranges::is_partitioned(
        hpx::execution::par_simd, many_values, pred));
    HPX_TEST(hpx::ranges::is_partitioned(
        hpx::execution::par_simd, many_values, pred, hpx::identity{}));
    HPX_TEST(hpx::ranges::is_partitioned(
        hpx::execution::simd, many_values, pred, mutable_scalar_projection{}));
    HPX_TEST(hpx::ranges::is_partitioned(hpx::execution::par_simd, many_values,
        pred, mutable_scalar_projection{}));
    if (lanes > 1)
        HPX_TEST_LT(std::size_t(0), pack_calls.load());

    many_values.back() = 0;
    HPX_TEST(!hpx::ranges::is_partitioned(hpx::execution::par_simd, many_values,
        pred, mutable_scalar_projection{}));

    std::vector<record> records = {{0}, {0}, {1}, {1}};
    auto const record_pred = [](int key) { return key < 1; };
    HPX_TEST(hpx::ranges::is_partitioned(
        hpx::execution::simd, records, record_pred, &record::key));

    records.back().key = 0;
    HPX_TEST(!hpx::ranges::is_partitioned(
        hpx::execution::par_simd, records, record_pred, &record::key));
}

int hpx_main()
{
    test_simd_boundaries();
    test_parallel_and_tasks();
    test_scalar_fallbacks();
    test_ranges_and_projection();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.os_threads=4"};

    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
