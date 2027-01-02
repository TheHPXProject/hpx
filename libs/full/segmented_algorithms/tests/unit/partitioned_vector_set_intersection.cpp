//  Copyright (c) 2027 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// counts its instances, to detect results that are never released
std::atomic<std::ptrdiff_t> live_records(0);

struct record
{
    int key = 0;
    int id = 0;

    record() noexcept
    {
        ++live_records;
    }
    record(int k, int i) noexcept
      : key(k)
      , id(i)
    {
        ++live_records;
    }
    record(record const& rhs) noexcept
      : key(rhs.key)
      , id(rhs.id)
    {
        ++live_records;
    }
    record& operator=(record const& rhs) noexcept = default;
    ~record()
    {
        --live_records;
    }

    friend bool operator==(record const& lhs, record const& rhs) noexcept
    {
        return lhs.key == rhs.key && lhs.id == rhs.id;
    }
    friend bool operator<(record const& lhs, record const& rhs) noexcept
    {
        return lhs.key < rhs.key;
    }
    friend std::ostream& operator<<(std::ostream& os, record const& r)
    {
        return os << r.key << "/" << r.id;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & key & id;
    }
};

HPX_REGISTER_PARTITIONED_VECTOR(record)
HPX_REGISTER_PARTITIONED_VECTOR(bool)
#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

std::ptrdiff_t count_live_records()
{
    return live_records.load();
}
HPX_PLAIN_ACTION(count_live_records, count_live_records_action)

// descending order, throws if it sees the given value
struct checked_greater
{
    int trigger = -1;

    bool operator()(int lhs, int rhs) const
    {
        if (lhs == trigger || rhs == trigger)
            throw std::runtime_error("expected");
        return lhs > rhs;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & trigger;
    }
};

struct record_key
{
    // (the elements of the inputs are not const)
    int operator()(record& r) const
    {
        return r.key;
    }
};

struct half
{
    int operator()(int value) const
    {
        return value / 2;
    }
};

namespace {

    std::vector<hpx::id_type> localities;

    // the given number of partitions, in turn on all localities
    hpx::container_distribution_policy layout(
        std::size_t partitions, std::size_t first_locality = 0)
    {
        std::vector<hpx::id_type> owners;
        for (std::size_t i = 0; i != partitions; ++i)
        {
            owners.push_back(
                localities[(first_locality + i) % localities.size()]);
        }
        return hpx::container_layout(partitions, HPX_MOVE(owners));
    }

    template <typename T>
    void assign(hpx::partitioned_vector<T>& dest, std::vector<T> const& values)
    {
        auto first = values.begin();
        std::size_t part = 0;
        for (std::size_t const size : dest.get_partition_sizes())
        {
            auto const last =
                std::next(first, static_cast<std::ptrdiff_t>(size));
            dest.set_values(part++, std::vector<std::size_t>(),
                    std::vector<T>(first, last))
                .get();
            first = last;
        }
    }

    template <typename T>
    std::vector<T> collect(hpx::partitioned_vector<T> const& source)
    {
        std::vector<T> result;
        for (std::size_t i = 0; i != source.get_partition_sizes().size(); ++i)
        {
            auto const values = source.get_values(i).get();
            result.insert(result.end(), values.begin(), values.end());
        }
        return result;
    }

    template <typename T>
    void test_equal(
        std::vector<T> const& actual, std::vector<T> const& expected)
    {
        HPX_TEST_EQ(actual.size(), expected.size());
        HPX_TEST(actual == expected);
    }

    template <typename T>
    decltype(auto) get(T&& result)
    {
        if constexpr (hpx::traits::is_future_v<std::decay_t<T>>)
            return result.get();
        else
            return HPX_FORWARD(T, result);
    }

    template <typename T>
    T make_value(int key, int id)
    {
        if constexpr (std::is_same_v<T, record>)
            return record(key, id);
        else
            return key;
    }

    template <typename T>
    std::vector<T> make_sorted(
        std::mt19937& gen, std::size_t size, int max, int first_id = 0)
    {
        std::uniform_int_distribution<int> dist(0, max);
        std::vector<int> keys(size);
        std::generate(keys.begin(), keys.end(), [&] { return dist(gen); });
        std::sort(keys.begin(), keys.end());

        std::vector<T> values;
        for (int const key : keys)
            values.push_back(make_value<T>(key, first_id++));
        return values;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Compares with std::set_intersection for parts of the vectors. The
    // elements of the destination outside of the result must not change.
    // A chunk size of zero stands for the public algorithm.
    template <typename Policy, typename T>
    void test_ranges(Policy policy, std::vector<T> const& values1,
        std::vector<T> const& values2, std::size_t partitions1,
        std::size_t partitions2, std::size_t partitions3,
        std::size_t chunk_size, std::ptrdiff_t skip_front = 0,
        std::ptrdiff_t skip_back = 0)
    {
        std::vector<T> expected(
            (std::min) (values1.size(), values2.size()) + 5, T());
        auto const count = std::distance(expected.begin(),
            std::set_intersection(values1.begin() + skip_front,
                values1.end() - skip_back, values2.begin() + skip_front,
                values2.end() - skip_back, expected.begin() + 3));

        hpx::partitioned_vector<T> input1(values1.size(), layout(partitions1));
        hpx::partitioned_vector<T> input2(
            values2.size(), layout(partitions2, 1));
        hpx::partitioned_vector<T> output(
            expected.size(), layout(partitions3, 2));
        assign(input1, values1);
        assign(input2, values2);

        auto const first1 = input1.begin() + skip_front;
        auto const last1 = input1.end() - skip_back;
        auto const first2 = input2.begin() + skip_front;
        auto const last2 = input2.end() - skip_back;
        auto const dest = output.begin() + 3;

        if (chunk_size == 0)
        {
            auto const result = get(hpx::set_intersection(
                policy, first1, last1, first2, last2, dest));
            HPX_TEST(result == output.begin() + count);
        }
        else
        {
            auto const result =
                get(hpx::parallel::detail::segmented_set_intersection(policy,
                    first1, last1, first2, last2, dest,
                    hpx::parallel::detail::less(), hpx::identity_v,
                    hpx::identity_v, chunk_size));
            HPX_TEST(result.in1 == last1);
            HPX_TEST(result.in2 == last2);
            HPX_TEST(result.out == output.begin() + count);
        }
        test_equal(collect(output), expected);
    }

    template <typename Policy>
    void test_policy(Policy policy, std::mt19937& gen)
    {
        // few different values: groups of equal elements cross the borders of
        // partitions and chunks
        for (int const max : {5, 300, 5000})
        {
            auto const values1 = make_sorted<record>(gen, 503, max);
            auto const values2 = make_sorted<record>(gen, 311, max, 10000);
            test_ranges(policy, values1, values2, 4, 4, 4, 0);
            test_ranges(policy, values1, values2, 7, 3, 5, 0, 9, 14);
            test_ranges(policy, values1, values2, 5, 9, 2, 40);
            test_ranges(policy, values2, values1, 1, 6, 11, 23, 100, 1);
        }

        auto const values = make_sorted<int>(gen, 400, 1000);
        std::vector<int> const same(400, 7);
        std::vector<int> const large(150, 2000);

        test_ranges(policy, values, values, 4, 4, 4, 0);    // all match
        test_ranges(policy, values, values, 4, 3, 7, 16);
        test_ranges(policy, values, large, 4, 4, 4, 0);    // no match
        test_ranges(policy, same, same, 4, 3, 5, 0);       // one value
        test_ranges(policy, same, same, 4, 3, 5, 16);
        test_ranges(policy, values, values, 4, 4, 4, 0, 200, 200);    // empty
        test_ranges(policy, values, {1000}, 4, 1, 1, 0);
    }

    ///////////////////////////////////////////////////////////////////////////
    void test_overloads(std::mt19937& gen)
    {
        // the second input is sorted by half of its values
        auto const values1 = make_sorted<record>(gen, 300, 200);
        auto const values2 = make_sorted<int>(gen, 200, 400);
        std::vector<record> expected;
        {
            std::vector<int> halves;
            for (int const value : values2)
                halves.push_back(value / 2);

            std::size_t j = 0;
            for (record const& value : values1)
            {
                while (j != halves.size() && halves[j] < value.key)
                    ++j;
                if (j != halves.size() && halves[j] == value.key)
                {
                    expected.push_back(value);
                    ++j;
                }
            }
        }
        auto const count = static_cast<std::ptrdiff_t>(expected.size());
        expected.resize(300);

        hpx::partitioned_vector<record> input1(300, layout(4));
        hpx::partitioned_vector<int> input2(200, layout(3, 1));
        assign(input1, values1);
        assign(input2, values2);

        auto test = [&](auto&&... policy) {
            hpx::partitioned_vector<record> output(300, layout(5, 2));
            auto const result = get(hpx::ranges::set_intersection(policy...,
                input1.begin(), input1.end(), input2.begin(), input2.end(),
                output.begin(), hpx::ranges::less(), record_key(), half()));
            HPX_TEST(result.in1 == input1.end());
            HPX_TEST(result.in2 == input2.end());
            HPX_TEST(result.out == output.begin() + count);
            test_equal(collect(output), expected);
        };
        test();
        test(hpx::execution::seq);
        test(hpx::execution::par);
        test(hpx::execution::par(hpx::execution::task));

        // Many results in the same partition of a destination that packs its
        // elements: concurrent writes would lose some of them.
        std::vector<int> ones(20000);
        std::iota(ones.begin(), ones.end(), 1);
        hpx::partitioned_vector<int> input5(ones.size(), layout(4));
        assign(input5, ones);
        for (int i = 0; i != 5; ++i)
        {
            hpx::partitioned_vector<bool> bits(ones.size(), layout(1));
            auto const last = hpx::parallel::detail::segmented_set_intersection(
                hpx::execution::par, input5.begin(), input5.end(),
                input5.begin(), input5.end(), bits.begin(),
                hpx::parallel::detail::less(), hpx::identity_v, hpx::identity_v,
                333)
                                  .out;
            HPX_TEST(last == bits.end());
            test_equal(collect(bits), std::vector<bool>(ones.size(), true));
        }

        // packed inputs
        std::vector<bool> flags1(50, false);
        std::vector<bool> flags2(20, false);
        flags1.resize(80, true);
        flags2.resize(90, true);
        std::vector<bool> expected_flags(20, false);
        expected_flags.resize(50, true);
        hpx::partitioned_vector<bool> input6(flags1.size(), layout(4));
        hpx::partitioned_vector<bool> input7(flags2.size(), layout(3, 1));
        hpx::partitioned_vector<bool> flags(50, layout(4, 2));
        assign(input6, flags1);
        assign(input7, flags2);
        HPX_TEST(hpx::set_intersection(hpx::execution::par, input6.begin(),
                     input6.end(), input7.begin(), input7.end(),
                     flags.begin()) == flags.end());
        test_equal(collect(flags), expected_flags);

        // no result, and a destination without elements
        hpx::partitioned_vector<int> empty;
        std::vector<int> const negative(200, -1);
        hpx::partitioned_vector<int> input4(200, layout(4));
        assign(input4, negative);
        HPX_TEST(hpx::set_intersection(hpx::execution::par, input2.begin(),
                     input2.end(), input4.begin(), input4.end(),
                     empty.begin()) == empty.begin());

        // without a policy, and a comparison with a state
        std::vector<int> descending(values2.rbegin(), values2.rend());
        hpx::partitioned_vector<int> input3(200, layout(4));
        hpx::partitioned_vector<int> output(200, layout(4));
        assign(input3, descending);
        auto const result = hpx::set_intersection(input3.begin(), input3.end(),
            input3.begin(), input3.end(), output.begin(), checked_greater());
        HPX_TEST(result == output.end());
        test_equal(collect(output), descending);
    }

    ///////////////////////////////////////////////////////////////////////////
    // on all localities together
    std::ptrdiff_t get_live_records()
    {
        std::ptrdiff_t result = 0;
        for (auto const& locality : localities)
            result += hpx::async<count_live_records_action>(locality).get();
        return result;
    }

    // If a comparison throws, nothing is written and the results that the
    // other localities have already computed are released.
    template <typename Policy>
    void test_exceptions(Policy policy)
    {
        std::size_t const size = 400;
        std::vector<record> values;
        for (int i = 0; i != static_cast<int>(size); ++i)
            values.emplace_back(static_cast<int>(size) - i, i);

        hpx::partitioned_vector<record> input(size, layout(4));
        hpx::partitioned_vector<record> output(size, layout(4, 1));
        assign(input, values);

        // 300 is the first element of a partition, 250 is inside of one
        for (int const trigger : {300, 250, 1})
        {
            bool caught = false;
            try
            {
                get(hpx::ranges::set_intersection(policy, input.begin(),
                    input.end(), input.begin(), input.end(), output.begin(),
                    checked_greater{trigger}, record_key(), record_key()));
            }
            catch (hpx::exception_list const& e)
            {
                caught = true;
                HPX_TEST(e.size() != 0);
            }
            HPX_TEST(caught);

            // only the elements of values, input, and output are left (the last
            // messages may still be released)
            auto const expected = static_cast<std::ptrdiff_t>(3 * size);
            auto live = get_live_records();
            for (int i = 0; i != 200 && live != expected; ++i)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
                live = get_live_records();
            }
            HPX_TEST_EQ(live, expected);
            test_equal(collect(output), std::vector<record>(size));
        }

        // the same call works if nothing throws
        auto const result = get(hpx::ranges::set_intersection(policy,
            input.begin(), input.end(), input.begin(), input.end(),
            output.begin(), checked_greater(), record_key(), record_key()));
        HPX_TEST(result.out == output.end());
        test_equal(collect(output), values);
    }
}    // namespace

int main()
{
    unsigned int const seed = std::random_device{}();
    std::cout << "using seed: " << seed << std::endl;
    std::mt19937 gen(seed);

    localities = hpx::find_all_localities();

    test_policy(hpx::execution::seq, gen);
    test_policy(hpx::execution::par, gen);
    test_policy(hpx::execution::seq(hpx::execution::task), gen);
    test_policy(hpx::execution::par(hpx::execution::task), gen);

    auto const values = make_sorted<int>(gen, 400, 300);
    test_ranges(hpx::execution::par_unseq, values, values, 4, 3, 5, 16);

    test_overloads(gen);

    test_exceptions(hpx::execution::seq);
    test_exceptions(hpx::execution::par);
    test_exceptions(hpx::execution::par(hpx::execution::task));

    localities.clear();
    return hpx::util::report_errors();
}
#endif
