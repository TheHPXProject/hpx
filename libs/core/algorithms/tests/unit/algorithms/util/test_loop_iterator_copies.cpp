//  Copyright (c) 2027 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The loops must not copy an iterator for every element: copying one that
// shares the ownership of its data updates a reference count that all threads
// use.

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <compare>
#include <cstddef>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

std::atomic<std::size_t> copies(0);

// Iterator sharing the ownership of the data it refers to, like the iterators
// for the partitions of a partitioned_vector.
template <typename Concept>
struct basic_owning_iterator
{
    using iterator_concept = Concept;
    using iterator_category = std::random_access_iterator_tag;
    using value_type = int;
    using difference_type = std::ptrdiff_t;
    using pointer = int*;
    using reference = int&;

    basic_owning_iterator() = default;

    explicit basic_owning_iterator(
        std::shared_ptr<std::vector<int>> const& data)
      : data_(data)
      , pos_(data->data())
    {
    }

    basic_owning_iterator(basic_owning_iterator const& rhs)
      : data_(rhs.data_)
      , pos_(rhs.pos_)
    {
        ++copies;
    }

    basic_owning_iterator(basic_owning_iterator&& rhs) = default;

    basic_owning_iterator& operator=(basic_owning_iterator const& rhs)
    {
        if (this != &rhs)
        {
            data_ = rhs.data_;
            pos_ = rhs.pos_;
        }
        ++copies;
        return *this;
    }

    basic_owning_iterator& operator=(basic_owning_iterator&& rhs) = default;

    ~basic_owning_iterator() = default;

    reference operator*() const
    {
        return *pos_;
    }
    pointer operator->() const
    {
        return pos_;
    }
    reference operator[](difference_type n) const
    {
        return pos_[n];
    }

    basic_owning_iterator& operator++()
    {
        ++pos_;
        return *this;
    }
    basic_owning_iterator operator++(int)
    {
        auto result = *this;
        ++pos_;
        return result;
    }
    basic_owning_iterator& operator--()
    {
        --pos_;
        return *this;
    }
    basic_owning_iterator operator--(int)
    {
        auto result = *this;
        --pos_;
        return result;
    }
    basic_owning_iterator& operator+=(difference_type n)
    {
        pos_ += n;
        return *this;
    }
    basic_owning_iterator& operator-=(difference_type n)
    {
        pos_ -= n;
        return *this;
    }

    friend basic_owning_iterator operator+(
        basic_owning_iterator const& it, difference_type n)
    {
        auto result = it;
        result += n;
        return result;
    }
    friend basic_owning_iterator operator+(
        difference_type n, basic_owning_iterator const& it)
    {
        return it + n;
    }
    friend basic_owning_iterator operator-(
        basic_owning_iterator const& it, difference_type n)
    {
        auto result = it;
        result -= n;
        return result;
    }
    friend difference_type operator-(
        basic_owning_iterator const& lhs, basic_owning_iterator const& rhs)
    {
        return lhs.pos_ - rhs.pos_;
    }

    friend bool operator==(
        basic_owning_iterator const& lhs, basic_owning_iterator const& rhs)
    {
        return lhs.pos_ == rhs.pos_;
    }
    friend auto operator<=>(
        basic_owning_iterator const& lhs, basic_owning_iterator const& rhs)
    {
        return lhs.pos_ <=> rhs.pos_;
    }

private:
    std::shared_ptr<std::vector<int>> data_;
    int* pos_ = nullptr;
};

using owning_iterator = basic_owning_iterator<std::random_access_iterator_tag>;
static_assert(std::random_access_iterator<owning_iterator>);
static_assert(!std::contiguous_iterator<owning_iterator>);

// The iterators of a std::vector look like this in MSVC debug builds: they are
// contiguous, but not trivially destructible.
using contiguous_owning_iterator =
    basic_owning_iterator<std::contiguous_iterator_tag>;
static_assert(std::contiguous_iterator<contiguous_owning_iterator>);

constexpr std::size_t size = 1000003;

// The sum of all elements, this needs more than 32 bits.
constexpr long long sum =
    static_cast<long long>(size) * static_cast<long long>(size - 1) / 2;
static_assert(sum == 500002500003);

// The number of copies may depend on the number of chunks, but not on the
// number of elements.
template <typename F>
void test_copies(std::string const& name, F&& f)
{
    copies = 0;
    f();

    std::size_t const count = copies;
    HPX_TEST_LT(count, size / 10);

    std::cout << name << ": " << count << " iterator copies for " << size
              << " elements\n";
}

struct test_data
{
    test_data()
      : source(std::make_shared<std::vector<int>>(size))
      , dest(std::make_shared<std::vector<int>>(size))
    {
        std::iota(source->begin(), source->end(), 0);
    }

    // dest[i] == f(i) for all elements
    template <typename F>
    void test_dest(F&& f) const
    {
        std::size_t errors = 0;
        for (std::size_t i = 0; i != size; ++i)
        {
            if ((*dest)[i] != f(static_cast<int>(i)))
                ++errors;
        }
        HPX_TEST_EQ(errors, static_cast<std::size_t>(0));
    }

    std::shared_ptr<std::vector<int>> source;
    std::shared_ptr<std::vector<int>> dest;
};

void test_loops()
{
    namespace util = hpx::parallel::util;
    using policy = hpx::execution::sequenced_policy;

    test_data data;
    owning_iterator const first(data.source);
    owning_iterator const dest(data.dest);
    owning_iterator const last = first + size;

    test_copies("loop_n", [&] {
        long long result = 0;
        auto const end = util::loop_n<policy>(
            first, size, [&](auto const& it) { result += *it; });
        HPX_TEST(end == last);
        HPX_TEST_EQ(result, sum);
    });

    test_copies("loop_n_ind", [&] {
        long long result = 0;
        auto const end =
            util::loop_n_ind<policy>(first, size, [&](int v) { result += v; });
        HPX_TEST(end == last);
        HPX_TEST_EQ(result, sum);
    });

    test_copies("loop_idx_n", [&] {
        std::size_t errors = 0;
        auto const end =
            util::loop_idx_n<policy>(0, first, size, [&](int v, std::size_t i) {
                if (static_cast<std::size_t>(v) != i)
                    ++errors;
            });
        HPX_TEST(end == last);
        HPX_TEST_EQ(errors, static_cast<std::size_t>(0));
    });

    test_copies("transform_loop_n", [&] {
        util::transform_loop_n<policy>(
            first, size, dest, [](auto const& it) { return *it + 1; });
    });
    data.test_dest([](int i) { return i + 1; });

    test_copies("transform_loop_n_ind", [&] {
        auto const end = util::transform_loop_n_ind<policy>(
            first, size, dest, [](int v) { return v + 2; });
        HPX_TEST(end.first == last);
        HPX_TEST(end.second == dest + size);
    });
    data.test_dest([](int i) { return i + 2; });

    test_copies("transform_binary_loop_n", [&] {
        util::transform_binary_loop_n<policy>(first, size, first, dest,
            [](auto const& it1, auto const& it2) { return *it1 - *it2; });
    });
    data.test_dest([](int) { return 0; });

    test_copies("transform_binary_loop_ind_n", [&] {
        util::transform_binary_loop_ind_n<policy>(first, size, first, dest,
            [](int v1, int v2) { return v1 - v2 + 1; });
    });
    data.test_dest([](int) { return 1; });
}

// The input is cheap to copy, but the output is not.
void test_pointer_input()
{
    namespace util = hpx::parallel::util;
    using policy = hpx::execution::sequenced_policy;

    test_data data;
    int const* const first = data.source->data();
    int const* const last = first + size;
    owning_iterator const dest(data.dest);

    test_copies("transform_loop_n, pointer input", [&] {
        auto const end = util::transform_loop_n<policy>(
            first, size, dest, [](auto const& it) { return *it + 1; });
        HPX_TEST(end.first == last);
        HPX_TEST(end.second == dest + size);
    });
    data.test_dest([](int i) { return i + 1; });

    test_copies("transform_loop_n_ind, pointer input", [&] {
        auto const end = util::transform_loop_n_ind<policy>(
            first, size, dest, [](int v) { return v + 2; });
        HPX_TEST(end.first == last);
        HPX_TEST(end.second == dest + size);
    });
    data.test_dest([](int i) { return i + 2; });

    // the other numbers of elements that remain after the unrolled loop
    for (std::size_t count = 0; count != 9; ++count)
    {
        std::fill_n(data.dest->begin(), 10, -1);
        auto const end1 = util::transform_loop_n<policy>(
            first, count, dest, [](auto const& it) { return *it + 1; });
        HPX_TEST(end1.first == first + count);
        HPX_TEST(end1.second == dest + count);
        for (std::size_t i = 0; i != 10; ++i)
        {
            HPX_TEST_EQ(
                (*data.dest)[i], i < count ? static_cast<int>(i) + 1 : -1);
        }

        auto const end2 = util::transform_loop_n_ind<policy>(
            first, count, dest, [](int v) { return v + 2; });
        HPX_TEST(end2.first == first + count);
        HPX_TEST(end2.second == dest + count);
        for (std::size_t i = 0; i != 10; ++i)
        {
            HPX_TEST_EQ(
                (*data.dest)[i], i < count ? static_cast<int>(i) + 2 : -1);
        }
    }
}

// The loops that call the function with the elements use plain pointers for
// contiguous iterators.
void test_contiguous_loops()
{
    namespace util = hpx::parallel::util;
    using policy = hpx::execution::sequenced_policy;

    test_data data;
    contiguous_owning_iterator const first(data.source);
    contiguous_owning_iterator const dest(data.dest);
    contiguous_owning_iterator const last = first + size;

    test_copies("loop_n_ind, contiguous", [&] {
        long long result = 0;
        util::loop_n_ind<policy>(first, size, [&](int v) { result += v; });
        HPX_TEST_EQ(result, sum);
    });

    test_copies("loop_idx_n, contiguous", [&] {
        std::size_t errors = 0;
        auto const end =
            util::loop_idx_n<policy>(0, first, size, [&](int v, std::size_t i) {
                if (static_cast<std::size_t>(v) != i)
                    ++errors;
            });
        HPX_TEST(end == last);
        HPX_TEST_EQ(errors, static_cast<std::size_t>(0));
    });

    test_copies("transform_loop_n_ind, contiguous", [&] {
        auto const end = util::transform_loop_n_ind<policy>(
            first, size, dest, [](int v) { return v + 1; });
        HPX_TEST(end.first == last);
        HPX_TEST(end.second == dest + size);
    });
    data.test_dest([](int i) { return i + 1; });
}

template <typename ExPolicy>
void test_algorithms(std::string const& name, ExPolicy&& policy)
{
    test_data data;
    owning_iterator const first(data.source);
    owning_iterator const dest(data.dest);
    owning_iterator const last = first + size;

    auto const is_odd = [](int v) { return v % 2 != 0; };

    test_copies("count_if, " + name, [&] {
        HPX_TEST_EQ(hpx::count_if(policy, first, last, is_odd),
            static_cast<std::ptrdiff_t>(size / 2));
    });

    test_copies("transform, " + name, [&] {
        hpx::transform(policy, first, last, dest, [](int v) { return v + 1; });
    });
    data.test_dest([](int i) { return i + 1; });

    test_copies("replace_copy_if, " + name,
        [&] { hpx::replace_copy_if(policy, first, last, dest, is_odd, -1); });
    data.test_dest([&](int i) { return is_odd(i) ? -1 : i; });

    test_copies("replace_copy, " + name,
        [&] { hpx::replace_copy(policy, first, last, dest, 7, -1); });
    data.test_dest([](int i) { return i == 7 ? -1 : i; });

    test_copies("is_sorted, " + name,
        [&] { HPX_TEST(hpx::is_sorted(policy, first, last)); });

    test_copies("is_sorted_until, " + name,
        [&] { HPX_TEST(hpx::is_sorted_until(policy, first, last) == last); });
}

int hpx_main()
{
    test_loops();
    test_pointer_input();
    test_contiguous_loops();
    test_algorithms("par", hpx::execution::par);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
