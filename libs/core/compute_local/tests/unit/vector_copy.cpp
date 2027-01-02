//  Copyright (c) 2026 Abhishek Kumar
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/compute_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// counts the live objects; the copy constructor throws once
// copies_until_throw reaches 0 (never if it's negative)
struct counted
{
    static int alive;
    static int copies_until_throw;

    explicit counted(int v = 0) noexcept
      : value(v)
    {
        ++alive;
    }

    counted(counted const& rhs)
      : value(rhs.value)
    {
        if (copies_until_throw == 0)
        {
            throw std::runtime_error("counted: copy failed");
        }
        if (copies_until_throw > 0)
        {
            --copies_until_throw;
        }
        ++alive;
    }

    counted& operator=(counted const&) = default;

    ~counted()
    {
        --alive;
    }

    int value;
};

int counted::alive = 0;
int counted::copies_until_throw = -1;

using counted_vector = hpx::compute::vector<counted>;

int value_of(int v)
{
    return v;
}

int value_of(counted const& c)
{
    return c.value;
}

template <typename Vector>
void test_values(Vector const& v, std::vector<int> const& expected)
{
    HPX_TEST_EQ(v.size(), expected.size());
    for (std::size_t i = 0; i != v.size() && i != expected.size(); ++i)
    {
        HPX_TEST_EQ(value_of(v[i]), expected[i]);
    }
}

///////////////////////////////////////////////////////////////////////////////
template <typename Allocator>
void test_copy(Allocator const& alloc)
{
    using vector_type = hpx::compute::vector<int, Allocator>;

    std::vector<int> const source = {1, 2, 3, 4};

    vector_type v(source.begin(), source.end(), alloc);
    test_values(v, source);

    vector_type w(v);
    test_values(w, source);

    vector_type x(v, alloc);
    test_values(x, source);

    vector_type y({5, 6}, alloc);
    test_values(y, {5, 6});

    y = v;
    test_values(y, source);

    y.assign({7, 8});
    test_values(y, {7, 8});

    y.assign(source.begin(), source.end());
    test_values(y, source);
}

// each copy has to construct its elements: the number of live objects has to
// match after every step, and has to be back where it was at the end
void test_copy_lifetimes()
{
    std::vector<counted> const source = {counted(1), counted(2), counted(3)};
    HPX_TEST_EQ(counted::alive, 3);
    {
        counted_vector v(source.begin(), source.end());
        HPX_TEST_EQ(counted::alive, 6);
        test_values(v, {1, 2, 3});

        counted_vector w(v);
        HPX_TEST_EQ(counted::alive, 9);
        test_values(w, {1, 2, 3});

        counted_vector x(v, v.get_allocator());
        HPX_TEST_EQ(counted::alive, 12);
        test_values(x, {1, 2, 3});

        counted_vector y({counted(4), counted(5)}, v.get_allocator());
        HPX_TEST_EQ(counted::alive, 14);
        test_values(y, {4, 5});

        y = v;
        HPX_TEST_EQ(counted::alive, 15);
        test_values(y, {1, 2, 3});
    }
    HPX_TEST_EQ(counted::alive, 3);
}

void test_assign_lifetimes()
{
    std::vector<counted> const source = {counted(1), counted(2), counted(3)};
    {
        counted_vector v(1, counted(7));
        HPX_TEST_EQ(counted::alive, 4);

        // beyond capacity()
        v.assign(source.begin(), source.end());
        HPX_TEST_EQ(counted::alive, 6);
        test_values(v, {1, 2, 3});

        // within capacity()
        v.assign(source.begin(), source.begin() + 2);
        HPX_TEST_EQ(counted::alive, 5);
        test_values(v, {1, 2});

        v.assign({counted(8), counted(9), counted(10)});
        HPX_TEST_EQ(counted::alive, 6);
        test_values(v, {8, 9, 10});

        v.assign(2, counted(11));
        HPX_TEST_EQ(counted::alive, 5);
        test_values(v, {11, 11});
    }
    HPX_TEST_EQ(counted::alive, 3);
}

///////////////////////////////////////////////////////////////////////////////
// makes each copy throw in turn: nothing may leak, and a copy assignment that
// fails has to leave the target unchanged
void test_copy_throws()
{
    std::vector<counted> const source = {counted(1), counted(2), counted(3)};
    counted_vector const v(source.begin(), source.end());
    HPX_TEST_EQ(counted::alive, 6);

    for (int copies = 0; copies != 3; ++copies)
    {
        counted::copies_until_throw = copies;
        HPX_TEST_THROW(
            counted_vector(source.begin(), source.end()), std::runtime_error);
        HPX_TEST_EQ(counted::alive, 6);

        counted::copies_until_throw = copies;
        HPX_TEST_THROW(counted_vector{v}, std::runtime_error);
        HPX_TEST_EQ(counted::alive, 6);

        counted::copies_until_throw = copies;
        HPX_TEST_THROW(
            counted_vector(v, v.get_allocator()), std::runtime_error);
        HPX_TEST_EQ(counted::alive, 6);

        {
            counted::copies_until_throw = -1;
            counted_vector y(2, counted(4));
            HPX_TEST_EQ(counted::alive, 8);

            counted::copies_until_throw = copies;
            HPX_TEST_THROW(y = v, std::runtime_error);
            counted::copies_until_throw = -1;
            HPX_TEST_EQ(counted::alive, 8);
            test_values(y, {4, 4});
        }

        for (std::size_t size : {std::size_t(1), std::size_t(4)})
        {
            counted::copies_until_throw = -1;
            counted_vector y(size, counted(4));

            counted::copies_until_throw = copies;
            HPX_TEST_THROW(
                y.assign(source.begin(), source.end()), std::runtime_error);
            counted::copies_until_throw = -1;
            HPX_TEST_EQ(counted::alive, 6 + static_cast<int>(y.size()));

            counted::copies_until_throw = copies;
            HPX_TEST_THROW(y.assign(3, counted(5)), std::runtime_error);
            counted::copies_until_throw = -1;
            HPX_TEST_EQ(counted::alive, 6 + static_cast<int>(y.size()));
        }
        HPX_TEST_EQ(counted::alive, 6);
    }
    counted::copies_until_throw = -1;
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    test_copy(std::allocator<int>());
    test_copy(hpx::compute::host::block_allocator<int>());
    test_copy_lifetimes();
    test_assign_lifetimes();
    test_copy_throws();

    HPX_TEST_EQ(counted::alive, 0);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
