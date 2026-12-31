//  Copyright (c) 2026 Hammad Hashmi
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// std::hash and hash_value of dynamic_bitset: bitsets that compare equal hash
// equal, and bitsets can be used as keys of unordered containers.

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <functional>
#include <string>
#include <unordered_set>

template <typename Block>
void test_hash()
{
    using bitset_type = hpx::detail::dynamic_bitset<Block>;
    std::hash<bitset_type> const hasher;

    // empty bitsets
    {
        bitset_type const a;
        bitset_type const b;
        HPX_TEST_EQ(hasher(a), hasher(b));
        HPX_TEST_EQ(hasher(a), hash_value(a));
    }

    // equal bitsets built in different ways
    {
        bitset_type const a(std::string("1000000000000000000000000000000101"));
        bitset_type b(34);
        b.set(0);
        b.set(2);
        b.set(33);
        HPX_TEST(a == b);
        HPX_TEST_EQ(hasher(a), hasher(b));
        HPX_TEST_EQ(hash_value(a), hash_value(b));
        HPX_TEST_EQ(hasher(a), hash_value(a));
    }

    // shrinking clears the bits above the new size
    {
        bitset_type a(100);
        a.set();
        a.resize(10);
        bitset_type b(10);
        b.set();
        HPX_TEST(a == b);
        HPX_TEST_EQ(hasher(a), hasher(b));
    }

    // bitsets that differ in their size only
    {
        bitset_type const a(std::string("0"));
        bitset_type const b(std::string("00"));
        HPX_TEST(a != b);
        HPX_TEST_NEQ(hasher(a), hasher(b));
    }

    // bitsets that differ in one bit only
    {
        bitset_type a(70);
        bitset_type b(70);
        b.set(69);
        HPX_TEST_NEQ(hasher(a), hasher(b));
    }

    // keys of an unordered container
    {
        std::unordered_set<bitset_type> set;
        for (std::size_t i = 0; i != 64; ++i)
        {
            bitset_type b(64);
            b.set(i);
            set.insert(b);
        }
        HPX_TEST_EQ(set.size(), static_cast<std::size_t>(64));

        bitset_type probe(64);
        probe.set(17);
        HPX_TEST_EQ(set.count(probe), static_cast<std::size_t>(1));
        set.insert(probe);
        HPX_TEST_EQ(set.size(), static_cast<std::size_t>(64));

        bitset_type other_size(65);
        other_size.set(17);
        HPX_TEST_EQ(set.count(other_size), static_cast<std::size_t>(0));
    }
}

int main()
{
    test_hash<unsigned char>();
    test_hash<unsigned short>();
    test_hash<unsigned int>();
    test_hash<unsigned long>();
    test_hash<unsigned long long>();

    return hpx::util::report_errors();
}
