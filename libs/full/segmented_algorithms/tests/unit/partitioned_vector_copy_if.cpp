//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <memory>
#include <new>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace {
    struct divisible_by
    {
        explicit divisible_by(int divisor)
          : divisor(divisor)
        {
        }
        bool operator()(int x) const
        {
            return x % divisor == 0;
        }
        template <typename Archive>
        void serialize(Archive&, unsigned)
        {
        }
        int divisor;
    };
    template <typename Archive>
    void save_construct_data(Archive& ar, divisible_by const* pred, unsigned)
    {
        ar << pred->divisor;
    }
    template <typename Archive>
    void load_construct_data(Archive& ar, divisible_by* pred, unsigned)
    {
        int divisor;
        ar >> divisor;
        std::construct_at(pred, divisor);
    }

}    // namespace

struct odd
{
    bool operator()(int value) const
    {
        return value % 2 != 0;
    }
};

struct on_owner
{
    hpx::id_type id;

    bool operator()(int) const
    {
        return hpx::find_here() == id;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & id;
    }
};

struct fail_on_three
{
    bool allocation = false;

    bool operator()(int value) const
    {
        if (value == 3)
        {
            if (allocation)
                throw std::bad_alloc();
            throw std::runtime_error("copy_if predicate");
        }
        return true;
    }
};

// Count any payload routed through the caller while both partitions
// are remote, whether they share an owner or use different owners.
struct owner_local_value
{
    static inline std::atomic<std::size_t> payload_visits{0};
    int value = 1;

    operator int() const
    {
        return value;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ++payload_visits;
        ar & value;
    }
};

template <>
struct hpx::traits::is_bitwise_serializable<owner_local_value> : std::false_type
{
};

HPX_IS_NOT_BITWISE_SERIALIZABLE(owner_local_value)
static_assert(!hpx::traits::is_bitwise_serializable_v<owner_local_value>);
HPX_REGISTER_PARTITIONED_VECTOR(owner_local_value)

void test_payload_routing(
    hpx::id_type const& owner, hpx::id_type const& destination)
{
    hpx::partitioned_vector<owner_local_value> input(
        3, hpx::explicit_container_layout({3}, {owner}));
    hpx::partitioned_vector<int> output(3, 0,
        hpx::explicit_container_layout({1, 2}, {destination, destination}));
    // A vector routed through this locality must exercise the counter.
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive archive(buffer);
        auto const before = owner_local_value::payload_visits.load();
        archive << std::vector<owner_local_value>(2);
        HPX_TEST_EQ(owner_local_value::payload_visits.load(), before + 2);
    }
    auto const visits = owner_local_value::payload_visits.load();
    auto result = hpx::copy_if(hpx::execution::par(hpx::execution::task),
        input.cbegin(), input.cend(), output.begin(), odd{})
                      .get();
    HPX_TEST(result == output.end());
    for (std::size_t i = 0; i != output.size(); ++i)
        HPX_TEST_EQ(static_cast<int>(output[i]), 1);
    HPX_TEST_EQ(owner_local_value::payload_visits.load(), visits);
}

int main()
{
    auto const localities = hpx::find_all_localities();
    auto const a = localities.front();
    auto const b = localities.back();
    hpx::partitioned_vector<int> input(
        12, hpx::explicit_container_layout({4, 1, 7}, {a, b, b}));
    hpx::partitioned_vector<int> output(
        12, -1, hpx::explicit_container_layout({3, 5, 4}, {b, a, b}));
    for (std::size_t i = 0; i != input.size(); ++i)
        input[i] = static_cast<int>(i);

    // Split both larger partitions into chunks of two. Matches straddle
    // chunk and destination boundaries and the predicate must travel.
    auto split_end = hpx::parallel::detail::run_copy_if(hpx::execution::par,
        input.cbegin(), input.cend(), output.begin(), divisible_by{1}, 2);
    HPX_TEST(split_end == output.end());
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        HPX_TEST_EQ(static_cast<int>(output[i]), static_cast<int>(i));
        output[i] = -1;
    }
#if defined(HPX_HAVE_DATAPAR)
    auto simd_end = hpx::copy_if(hpx::execution::par_simd, input.cbegin(),
        input.cend(), output.begin(), odd{});
    HPX_TEST(simd_end == output.begin() + 6);
    for (int i = 0; i != 6; ++i)
    {
        HPX_TEST_EQ(static_cast<int>(output[i]), 2 * i + 1);
        output[i] = -1;
    }
#endif

    auto const first = input.cbegin() + 1;
    auto const last = input.cend() - 1;
    auto const dest = output.begin() + 2;
    auto result = hpx::copy_if(
        hpx::execution::par(hpx::execution::task), first, last, dest, odd{})
                      .get();
    HPX_TEST(result == dest + 5);
    for (std::size_t i = 0; i != output.size(); ++i)
    {
        int const expected = i >= 2 && i < 7 ? static_cast<int>(2 * i) - 3 : -1;
        HPX_TEST_EQ(static_cast<int>(output[i]), expected);
    }

    HPX_TEST(hpx::copy_if(first, first, output.end(), odd{}) == output.end());
    HPX_TEST(hpx::copy_if(hpx::execution::seq, input.cbegin(), first,
                 output.end(), odd{}) == output.end());

    auto const tail = hpx::copy_if(input.cend() - 2, input.cend(), dest, odd{});
    HPX_TEST(tail == dest + 1);
    HPX_TEST_EQ(static_cast<int>(*dest), 11);
    auto seq_task = hpx::copy_if(hpx::execution::seq(hpx::execution::task),
        input.cbegin(), input.cbegin() + 4, dest, odd{});
    HPX_TEST(seq_task.get() == dest + 2);
    HPX_TEST_EQ(static_cast<int>(*dest), 1);
    HPX_TEST_EQ(static_cast<int>(*(dest + 1)), 3);

    auto const owner_result = hpx::copy_if(hpx::execution::par, input.cbegin(),
        input.cend(), output.begin(), on_owner{b});
    auto const skipped = a == b ? 0 : 4;
    HPX_TEST(owner_result == output.end() - skipped);
    for (int i = skipped; i != 12; ++i)
        HPX_TEST_EQ(static_cast<int>(output[i - skipped]), i);

#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    auto check_std_policy = [&](auto const& policy) {
        auto const pos = hpx::copy_if(
            policy, input.cbegin(), input.cend(), output.begin(), on_owner{b});
        HPX_TEST(pos == output.end() - skipped);
    };
    check_std_policy(std::execution::seq);
    check_std_policy(std::execution::par);
    check_std_policy(std::execution::par_unseq);
#if defined(HPX_HAVE_CXX20_STD_EXECUTION_POLICES)
    check_std_policy(std::execution::unseq);
#endif
#endif

    if (a != b)
        test_payload_routing(b, b);
    if (localities.size() > 2)
        test_payload_routing(b, localities[1]);

    // Multiple windows with alternating destinations. A chunk contains
    // both matches and misses; independent owner windows preserve input order.
    hpx::partitioned_vector<int> interleaved(
        64, hpx::explicit_container_layout({32, 32}, {a, b}));
    hpx::partitioned_vector<int> compacted(
        64, -1, hpx::explicit_container_layout({13, 51}, {b, a}));
    for (std::size_t i = 0; i != interleaved.size(); ++i)
        interleaved[i] = static_cast<int>(i);
    auto compact_end = hpx::parallel::detail::run_copy_if(hpx::execution::par,
        interleaved.cbegin(), interleaved.cend(), compacted.begin(), odd{}, 2);
    HPX_TEST(compact_end == compacted.begin() + 32);
    for (std::size_t i = 0; i != compacted.size(); ++i)
    {
        int const expected = i < 32 ? static_cast<int>(2 * i + 1) : -1;
        HPX_TEST_EQ(static_cast<int>(compacted[i]), expected);
    }

    // More source partitions than a single window; two output elements
    // at the end must remain untouched.
    hpx::partitioned_vector<int> many(
        24, 1, hpx::container_layout(12, localities));
    hpx::partitioned_vector<int> dense(
        26, -1, hpx::container_layout(5, localities));
    auto const end = hpx::copy_if(
        hpx::execution::par, many.cbegin(), many.cend(), dense.begin(), odd{});
    HPX_TEST(end == dense.begin() + 24);
    for (std::size_t i = 0; i != dense.size(); ++i)
        HPX_TEST_EQ(static_cast<int>(dense[i]), i < 24 ? 1 : -1);

    bool caught = false;
    auto failure = hpx::copy_if(hpx::execution::par(hpx::execution::task),
        first, last, dest, fail_on_three{});
    try
    {
        failure.get();
    }
    catch (hpx::exception_list const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    caught = false;
    try
    {
        hpx::copy_if(first, last, dest, fail_on_three{true});
    }
    catch (std::bad_alloc const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    return hpx::util::report_errors();
}
