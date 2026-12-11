//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The datapar loops build the packs of a counting iterator (see
// hpx::traits::counting_iterator_traits) from its first value and its stride:
// hpx::util::counting_iterator, and an iterator of another library that
// counts with a stride and specializes the trait.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// a counting iterator with a stride, as other libraries have them: the value
// at position n is first + n * stride
template <typename T>
class strided_counting_iterator
  : public hpx::util::iterator_facade<strided_counting_iterator<T>, T,
        std::random_access_iterator_tag, T>
{
public:
    // operator[] returns the value (no proxy), as for a C++20 random access
    // iterator
    using use_brackets_proxy = std::false_type;

    strided_counting_iterator() = default;

    strided_counting_iterator(T first, T stride) noexcept
      : first_(first)
      , stride_(stride)
    {
    }

    T stride() const noexcept
    {
        return stride_;
    }

    // the number of dereferences: the loops read the first value of a pack
    // only, not each of its elements
    static inline std::atomic<std::size_t> dereferences{0};

private:
    friend class hpx::util::iterator_core_access;

    T dereference() const noexcept
    {
        ++dereferences;
        return static_cast<T>(first_ + static_cast<T>(n_) * stride_);
    }

    bool equal(strided_counting_iterator const& rhs) const noexcept
    {
        return n_ == rhs.n_;
    }

    void increment() noexcept
    {
        ++n_;
    }

    void decrement() noexcept
    {
        --n_;
    }

    void advance(std::ptrdiff_t n) noexcept
    {
        n_ += n;
    }

    std::ptrdiff_t distance_to(
        strided_counting_iterator const& rhs) const noexcept
    {
        return rhs.n_ - n_;
    }

    T first_ = T(0);
    T stride_ = T(1);
    std::ptrdiff_t n_ = 0;
};

template <typename T>
struct hpx::traits::counting_iterator_traits<strided_counting_iterator<T>>
  : std::true_type
{
    static T stride(strided_counting_iterator<T> const& it) noexcept
    {
        return it.stride();
    }
};

static_assert(std::random_access_iterator<strided_counting_iterator<int>>);
static_assert(std::random_access_iterator<strided_counting_iterator<double>>);

static_assert(
    hpx::traits::is_counting_iterator_v<hpx::util::counting_iterator<int>>);
static_assert(hpx::traits::is_counting_iterator_v<
    hpx::util::counting_iterator<std::size_t>>);
static_assert(hpx::traits::counting_iterator_has_unit_stride_v<
    hpx::util::counting_iterator<int>>);
static_assert(
    hpx::traits::is_counting_iterator_v<strided_counting_iterator<int>>);
static_assert(!hpx::traits::counting_iterator_has_unit_stride_v<
    strided_counting_iterator<int>>);
static_assert(!hpx::traits::is_counting_iterator_v<int*>);
static_assert(!hpx::traits::is_counting_iterator_v<
    hpx::util::counting_iterator<std::vector<int>::iterator>>);

// dereferencing a counting iterator is a nano task, whether it declares its
// size (hpx::util::counting_iterator) or not
static_assert(
    hpx::traits::iterator_dereference_task_size_v<
        strided_counting_iterator<int>> == hpx::threads::task_size::nano);
static_assert(hpx::traits::iterator_dereference_task_size_v<
                  strided_counting_iterator<double> const&> ==
    hpx::threads::task_size::nano);
static_assert(
    hpx::traits::iterator_dereference_task_size_v<
        hpx::util::counting_iterator<int>> == hpx::threads::task_size::nano);

///////////////////////////////////////////////////////////////////////////////
// Calls for_each with the policy over size values from first, which count
// with stride; checks that each value is visited once, that the lanes of
// every pack count with the stride, and that the packs have more than one
// lane.
template <typename ExPolicy, typename Iter, typename T>
void test_counting_packs(
    ExPolicy&& policy, Iter first, T start, T stride, std::size_t size)
{
    std::vector<std::atomic<int>> seen(size);
    std::atomic<std::size_t> widest(0);
    std::atomic<int> wrong_lanes(0);

    // chunks of a fixed size, so that each part holds whole packs
    hpx::execution::experimental::static_chunk_size const chunk(1000);

    Iter last = first;
    std::advance(last, static_cast<std::ptrdiff_t>(size));

    std::size_t dereferences_before = 0;
    if constexpr (requires { Iter::dereferences.load(); })
    {
        dereferences_before = Iter::dereferences.load();
    }

    hpx::for_each(
        std::forward<ExPolicy>(policy).with(chunk), first, last, [&](auto v) {
            std::size_t const lanes = hpx::parallel::traits::size(v);
            T const v0 = hpx::parallel::traits::get(v, 0);
            for (std::size_t e = 0; e != lanes; ++e)
            {
                T const value = hpx::parallel::traits::get(v, e);
                if (value != static_cast<T>(v0 + static_cast<T>(e) * stride))
                {
                    ++wrong_lanes;
                }

                auto const index =
                    static_cast<std::size_t>((value - start) / stride);
                if (index < size)
                {
                    ++seen[index];
                }
                else
                {
                    ++wrong_lanes;
                }
            }

            std::size_t current = widest.load();
            while (lanes > current &&
                !widest.compare_exchange_weak(current, lanes))
            {
            }
        });

    HPX_TEST_EQ(wrong_lanes.load(), 0);
    for (std::size_t i = 0; i != size; ++i)
    {
        HPX_TEST_EQ(seen[i].load(), 1);
    }
    HPX_TEST_LT(static_cast<std::size_t>(1), widest.load());

    // one dereference per pack and per element of the tails of the parts:
    // at most size / lanes packs and fewer than lanes elements per part
    if constexpr (requires { Iter::dereferences.load(); })
    {
        std::size_t const lanes = widest.load();
        std::size_t const parts = (size + 999) / 1000;
        HPX_TEST_LTE(Iter::dereferences.load() - dereferences_before,
            size / lanes + parts * (lanes - 1));
    }
}

template <typename ExPolicy>
void test_counting_packs(ExPolicy const& policy)
{
    constexpr std::size_t size = 10007;

    test_counting_packs(
        policy, hpx::util::counting_iterator<int>(5), 5, 1, size);
    test_counting_packs(policy, hpx::util::counting_iterator<std::size_t>(3),
        std::size_t(3), std::size_t(1), size);
    test_counting_packs(
        policy, strided_counting_iterator<int>(-7, 3), -7, 3, size);
    test_counting_packs(
        policy, strided_counting_iterator<double>(0.25, 0.5), 0.25, 0.5, size);
}

int hpx_main()
{
    using namespace hpx::execution;

    test_counting_packs(simd);
    test_counting_packs(par_simd);
    test_counting_packs(fixed_size_simd<4>);
    test_counting_packs(par_fixed_size_simd<4>);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
