//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The datapar kernels of equal, mismatch, find_end and adjacent_find run on a
// zip_iterator of the two ranges. Check that they take the vector path (the
// predicate is called with packs), and that their results equal the
// sequential ones for ranges of different lengths and for ranges that are
// aligned differently. replace_copy runs on a zip_iterator of a range to
// const and the destination.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <list>
#include <numeric>
#include <string>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace datapar_detail = hpx::parallel::util::detail;

// a zip_iterator of contiguous iterators is datapar compatible, although it
// is not a std::random_access_iterator (its operator[] returns a proxy)
static_assert(datapar_detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<int*, int*>>);
static_assert(
    datapar_detail::iterator_datapar_compatible_v<hpx::util::zip_iterator<
        std::vector<int>::iterator, std::vector<int>::const_iterator>>);

// not if one of its iterators is not contiguous or its value type is not
// arithmetic
static_assert(!datapar_detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<int*, std::deque<int>::iterator>>);
static_assert(!datapar_detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<int*, std::list<int>::iterator>>);
static_assert(!datapar_detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<int*, std::string*>>);

// bool and long double aren't put into packs (not all backends support them),
// neither alone nor zipped; the lanes of their packs are never asked for
static_assert(!datapar_detail::iterator_datapar_compatible_v<bool*>);
static_assert(!datapar_detail::iterator_datapar_compatible_v<long double*>);
static_assert(!datapar_detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<bool*, bool*>>);
static_assert(!datapar_detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<int*, bool const*>>);
static_assert(!datapar_detail::iterator_datapar_compatible_v<
    hpx::util::zip_iterator<long double*, long double*>>);

// pairs of iterators: zip_iterators too, if their iterators have packs
static_assert(datapar_detail::iterators_datapar_compatible_v<int*, int*>);
static_assert(!datapar_detail::iterators_datapar_compatible_v<long double*,
    long double*>);
static_assert(datapar_detail::iterators_datapar_compatible_v<
    hpx::util::zip_iterator<int*, int*>, hpx::util::zip_iterator<int*, int*>>);
static_assert(!datapar_detail::iterators_datapar_compatible_v<
    hpx::util::zip_iterator<int*, long double*>,
    hpx::util::zip_iterator<int*, int*>>);

///////////////////////////////////////////////////////////////////////////////
// number of lanes of the native pack of T
template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T>>;

constexpr std::size_t lanes = lanes_of<int>;

// different value types only if their packs have the same number of lanes
static_assert(datapar_detail::iterator_datapar_compatible_v<
                  hpx::util::zip_iterator<int*, double const*>> ==
    (lanes_of<int> == lanes_of<double>) );
static_assert(datapar_detail::iterator_datapar_compatible_v<
                  hpx::util::zip_iterator<float*, std::int32_t const*>> ==
    (lanes_of<float> == lanes_of<std::int32_t>) );

// equality that counts its calls with packs
struct counting_equal
{
    std::atomic<std::size_t>* pack_calls;

    template <typename T1, typename T2>
    auto operator()(T1 const& lhs, T2 const& rhs) const
    {
        if constexpr (!std::is_arithmetic_v<T1>)
        {
            ++*pack_calls;
        }
        return lhs == rhs;
    }
};

// the vector path must have run if there are packs of more than one lane and
// the range has room for at least one pack at any alignment (checked for the
// sequential policy only: a parallel one may split the range into partitions
// shorter than a pack)
template <typename ExPolicy>
void test_pack_calls(
    std::atomic<std::size_t> const& pack_calls, std::size_t size)
{
    if constexpr (!hpx::is_parallel_execution_policy_v<ExPolicy>)
    {
        if (lanes > 1 && size >= 2 * lanes)
        {
            HPX_TEST_LT(std::size_t(0), pack_calls.load());
        }
    }
}

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy>
void test_equal(ExPolicy policy)
{
    std::size_t const size = 16 * lanes + 3;
    std::vector<int> a(size + lanes), b(size + 2 * lanes);
    std::iota(a.begin(), a.end(), 0);

    // all relative alignments of the two ranges
    for (std::size_t offset = 0; offset != lanes + 1; ++offset)
    {
        int const* pa = a.data();
        int* pb = b.data() + offset;
        std::copy(pa, pa + size, pb);

        std::atomic<std::size_t> pack_calls(0);
        HPX_TEST(
            hpx::equal(policy, pa, pa + size, pb, counting_equal{&pack_calls}));
        test_pack_calls<ExPolicy>(pack_calls, size);

        pack_calls = 0;
        HPX_TEST(hpx::equal(
            policy, pa, pa + size, pb, pb + size, counting_equal{&pack_calls}));
        test_pack_calls<ExPolicy>(pack_calls, size);

        // a difference anywhere
        for (std::size_t pos : {std::size_t(0), size / 2, size - 1})
        {
            pb[pos] = -1;
            HPX_TEST(!hpx::equal(policy, pa, pa + size, pb));
            HPX_TEST(!hpx::equal(policy, pa, pa + size, pb, pb + size));
            pb[pos] = pa[pos];
        }

        // ranges of different lengths are never equal, whatever the
        // elements of the longer range
        HPX_TEST(!hpx::equal(policy, pa, pa + size, pb, pb + size + 1));
        HPX_TEST(!hpx::equal(policy, pa, pa + size, pb, pb + size - 1));
        HPX_TEST(!hpx::equal(policy, pa, pa + size, pb, pb));
        HPX_TEST(hpx::equal(policy, pa, pa, pb, pb));
    }
}

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy>
void test_mismatch(ExPolicy policy)
{
    std::size_t const size = 16 * lanes + 3;
    std::vector<int> a(size + lanes), b(size + 2 * lanes);
    std::iota(a.begin(), a.end(), 0);

    for (std::size_t offset = 0; offset != lanes + 1; ++offset)
    {
        int const* pa = a.data();
        int* pb = b.data() + offset;
        std::copy(pa, pa + size, pb);

        // no difference
        std::atomic<std::size_t> pack_calls(0);
        auto r = hpx::mismatch(
            policy, pa, pa + size, pb, counting_equal{&pack_calls});
        HPX_TEST(r.first == pa + size && r.second == pb + size);
        test_pack_calls<ExPolicy>(pack_calls, size);

        pack_calls = 0;
        r = hpx::mismatch(
            policy, pa, pa + size, pb, pb + size, counting_equal{&pack_calls});
        HPX_TEST(r.first == pa + size && r.second == pb + size);
        test_pack_calls<ExPolicy>(pack_calls, size);

        // the first of two differences, at every position of a pack
        for (std::size_t pos = 0; pos != size - 1; ++pos)
        {
            pb[pos] = -1;
            pb[size - 1] = -1;

            r = hpx::mismatch(policy, pa, pa + size, pb);
            HPX_TEST(r.first == pa + pos && r.second == pb + pos);

            r = hpx::mismatch(policy, pa, pa + size, pb, pb + size);
            HPX_TEST(r.first == pa + pos && r.second == pb + pos);

            pb[pos] = pa[pos];
            pb[size - 1] = pa[size - 1];
        }

        // ranges of different lengths: the shorter one ends the comparison
        r = hpx::mismatch(policy, pa, pa + size, pb, pb + size - lanes);
        HPX_TEST(r.first == pa + size - lanes && r.second == pb + size - lanes);

        r = hpx::mismatch(policy, pa, pa + size - lanes, pb, pb + size);
        HPX_TEST(r.first == pa + size - lanes && r.second == pb + size - lanes);

        r = hpx::mismatch(policy, pa, pa + size, pb, pb);
        HPX_TEST(r.first == pa && r.second == pb);
    }
}

///////////////////////////////////////////////////////////////////////////////
// an end of a range of int that is not an iterator
struct int_sentinel
{
    int const* end;

    friend bool operator==(int const* it, int_sentinel const& s)
    {
        return it == s.end;
    }

    friend std::ptrdiff_t operator-(int_sentinel const& s, int const* it)
    {
        return s.end - it;
    }

    friend std::ptrdiff_t operator-(int const* it, int_sentinel const& s)
    {
        return it - s.end;
    }
};

template <typename ExPolicy>
void test_find_end(ExPolicy policy)
{
    std::size_t const size = 16 * lanes + 3;
    std::vector<int> haystack(size);
    std::iota(haystack.begin(), haystack.end(), 0);
    for (std::size_t i = 0; i < size; i += 5)
        haystack[i] = 0;

    for (std::size_t needle_size : {std::size_t(1), lanes, 2 * lanes + 1})
    {
        // the last occurrence, at every position
        for (std::size_t pos = 1; pos + needle_size <= size; ++pos)
        {
            auto const needle_first =
                haystack.begin() + static_cast<std::ptrdiff_t>(pos);
            std::vector<int> needle(needle_first,
                needle_first + static_cast<std::ptrdiff_t>(needle_size));

            auto const expected = std::find_end(
                haystack.begin(), haystack.end(), needle.begin(), needle.end());
            auto const result = hpx::find_end(policy, haystack.begin(),
                haystack.end(), needle.begin(), needle.end());
            HPX_TEST(result == expected);
        }
    }

    // the needle is compared with the haystack in packs
    {
        std::size_t const needle_size = 2 * lanes + 1;
        std::vector<int> needle(
            haystack.begin() + 1, haystack.begin() + 1 + needle_size);

        std::atomic<std::size_t> pack_calls(0);
        HPX_TEST(hpx::find_end(policy, haystack.begin(), haystack.end(),
                     needle.begin(), needle.end(),
                     counting_equal{&pack_calls}) == haystack.begin() + 1);
        test_pack_calls<ExPolicy>(pack_calls, needle_size);
    }

    // a needle that is not there, empty, or longer than the haystack
    std::vector<int> needle = {-1, -2};
    HPX_TEST(hpx::find_end(policy, haystack.begin(), haystack.end(),
                 needle.begin(), needle.end()) == haystack.end());
    HPX_TEST(hpx::find_end(policy, haystack.begin(), haystack.end(),
                 needle.begin(), needle.begin()) == haystack.end());

    std::vector<int> long_needle(haystack);
    long_needle.push_back(static_cast<int>(size));
    HPX_TEST(hpx::find_end(policy, haystack.begin(), haystack.end(),
                 long_needle.begin(), long_needle.end()) == haystack.end());

    // a haystack that ends with a sentinel: the result is an iterator
    int const* first = haystack.data();
    int_sentinel const last{haystack.data() + size};
    HPX_TEST(hpx::ranges::find_end(policy, first, last, needle.begin(),
                 needle.end()) == first + size);
    std::vector<int> const found(haystack.begin() + 1, haystack.begin() + 4);
    HPX_TEST(hpx::ranges::find_end(
                 policy, first, last, found.begin(), found.end()) == first + 1);
}

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy>
void test_adjacent_find(ExPolicy policy)
{
    std::size_t const size = 16 * lanes + 3;
    std::vector<int> v(size + lanes);

    // all alignments of the range
    for (std::size_t offset = 0; offset != lanes + 1; ++offset)
    {
        int* first = v.data() + offset;
        int* last = first + size;
        std::iota(first, last, 0);

        HPX_TEST(hpx::adjacent_find(policy, first, last) == last);

        std::atomic<std::size_t> pack_calls(0);
        HPX_TEST(hpx::adjacent_find(
                     policy, first, last, counting_equal{&pack_calls}) == last);
        test_pack_calls<ExPolicy>(pack_calls, size);

        // the first of two adjacent pairs, at every position
        for (std::size_t pos = 0; pos + 1 < size; ++pos)
        {
            int const saved = first[pos + 1];
            first[pos + 1] = first[pos];
            int const saved_last = first[size - 1];
            first[size - 1] = first[size - 2];

            HPX_TEST(hpx::adjacent_find(policy, first, last) == first + pos);

            first[size - 1] = saved_last;
            first[pos + 1] = saved;
        }
    }
}

///////////////////////////////////////////////////////////////////////////////
// a zip_iterator of a range to const and a range to write to: the stores skip
// the range to const
template <typename ExPolicy>
void test_replace_copy(ExPolicy policy)
{
    std::size_t const size = 16 * lanes + 3;
    std::vector<int> v(size + lanes);
    std::vector<int> expected(size), result(size + 2 * lanes);

    for (std::size_t offset = 0; offset != lanes + 1; ++offset)
    {
        int const* first = v.data() + offset;
        int* first_mutable = v.data() + offset;
        for (std::size_t i = 0; i != size; ++i)
            first_mutable[i] = static_cast<int>(i % 3);

        std::replace_copy(first, first + size, expected.begin(), 1, 42);

        int* dest = result.data() + (lanes - offset);
        auto r = hpx::replace_copy(policy, first, first + size, dest, 1, 42);
        HPX_TEST(r == dest + size);
        HPX_TEST(std::equal(expected.begin(), expected.end(), dest));
    }
}

///////////////////////////////////////////////////////////////////////////////
// Predicates the kernels call with packs: the known equality predicates are
// replaced by one that compares packs, others must accept packs (and give a
// mask), else the kernels take the scalar loop.
namespace {

    using int_zip = hpx::util::zip_iterator<int*, int const*>;

    template <typename Pred, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity,
        typename ExPolicy = hpx::execution::simd_policy>
    constexpr bool pred_applies =
        hpx::parallel::detail::datapar_zip_predicate_applies<ExPolicy, int_zip,
            Pred, Proj1, Proj2>();

    // compares the elements, but not packs
    struct scalar_equal
    {
        bool operator()(int lhs, int rhs) const
        {
            return lhs == rhs;
        }
    };

    // compares the elements and the packs of the native number of lanes,
    // but not packs of another number of lanes
    struct native_equal
    {
        using pack = hpx::parallel::traits::vector_pack_type_t<int>;

        bool operator()(int lhs, int rhs) const
        {
            return lhs == rhs;
        }

        auto operator()(pack const& lhs, pack const& rhs) const
        {
            return lhs == rhs;
        }
    };

    struct negate
    {
        template <typename T>
        T operator()(T const& t) const
        {
            return -t;
        }
    };
}    // namespace

static_assert(pred_applies<std::equal_to<int>>);
static_assert(pred_applies<std::equal_to<>>);
static_assert(pred_applies<std::ranges::equal_to>);
static_assert(pred_applies<hpx::parallel::detail::equal_to>);
static_assert(pred_applies<counting_equal>);
static_assert(!pred_applies<scalar_equal>);
static_assert(!pred_applies<std::equal_to<long>>);

// the packs of the number of lanes the policy asks for (SVE gives the
// native pack for any requested number)
static_assert(pred_applies<native_equal>);
static_assert(std::is_same_v<hpx::parallel::traits::vector_pack_type_t<int>,
                  hpx::parallel::traits::vector_pack_type_t<int, 2>> ||
    !pred_applies<native_equal, hpx::identity, hpx::identity,
        hpx::execution::fixed_size_simd_policy<2>>);
static_assert(pred_applies<std::equal_to<>, hpx::identity, hpx::identity,
    hpx::execution::fixed_size_simd_policy<2>>);

// a projection that is not the identity: called with packs
static_assert(pred_applies<std::equal_to<>, negate, negate>);
static_assert(!pred_applies<std::ranges::equal_to, negate, negate>);

// adjacent_find's combined predicate and projection
static_assert(
    pred_applies<hpx::parallel::util::invoke_projected<std::ranges::equal_to,
        hpx::identity>>);
static_assert(!pred_applies<
    hpx::parallel::util::invoke_projected<scalar_equal, hpx::identity>>);

template <typename ExPolicy, typename Pred>
void test_predicate(ExPolicy policy, Pred pred)
{
    std::size_t const size = 16 * lanes + 3;
    std::vector<int> a(size), b(size);
    std::iota(a.begin(), a.end(), 0);
    b = a;
    b[size / 2] = -1;

    HPX_TEST(hpx::equal(policy, a.begin(), a.end(), a.begin(), pred));
    HPX_TEST(!hpx::equal(policy, a.begin(), a.end(), b.begin(), b.end(), pred));

    auto const r =
        hpx::mismatch(policy, a.begin(), a.end(), b.begin(), b.end(), pred);
    HPX_TEST(r.first == a.begin() + size / 2);

    std::vector<int> needle(a.begin() + 5, a.begin() + 5 + lanes);
    HPX_TEST(hpx::find_end(policy, a.begin(), a.end(), needle.begin(),
                 needle.end(), pred) == a.begin() + 5);

    b[size - 2] = b[size - 3];
    HPX_TEST(hpx::adjacent_find(policy, b.begin(), b.end(), pred) ==
        b.begin() + (size - 3));
}

// the range algorithms (their default predicate is std::ranges::equal_to)
template <typename ExPolicy>
void test_range_predicates(ExPolicy policy)
{
    std::size_t const size = 16 * lanes + 3;
    std::vector<int> a(size), b(size);
    std::iota(a.begin(), a.end(), 0);
    b = a;

    HPX_TEST(hpx::ranges::equal(policy, a, b));
    b[size / 2] = -1;
    HPX_TEST(!hpx::ranges::equal(policy, a, b));

    auto const r = hpx::ranges::mismatch(policy, a, b);
    HPX_TEST(r.in1 == a.begin() + size / 2);

    std::vector<int> needle(a.begin() + 5, a.begin() + 5 + lanes);
    HPX_TEST(hpx::ranges::find_end(policy, a, needle) == a.begin() + 5);

    b[size - 2] = b[size - 3];
    HPX_TEST(hpx::ranges::adjacent_find(policy, b) == b.begin() + (size - 3));

    // with projections: called with packs (std::equal_to<>) or not
    // (std::ranges::equal_to)
    HPX_TEST(hpx::ranges::equal(
        policy, a, a, std::equal_to<>{}, negate{}, negate{}));
    HPX_TEST(!hpx::ranges::equal(
        policy, a, b, std::equal_to<>{}, negate{}, negate{}));
    HPX_TEST(hpx::ranges::equal(
        policy, a, a, std::ranges::equal_to{}, negate{}, negate{}));
    HPX_TEST(!hpx::ranges::equal(
        policy, a, b, std::ranges::equal_to{}, negate{}, negate{}));
}

///////////////////////////////////////////////////////////////////////////////
// empty ranges and ranges shorter than a pack: the loops must not look at the
// alignment of an end iterator (checked iterators assert when it is
// dereferenced)
template <typename ExPolicy>
void test_short_ranges(ExPolicy policy)
{
    for (std::size_t size = 0; size != lanes + 1; ++size)
    {
        std::vector<int> a(size), b(size);
        std::iota(a.begin(), a.end(), 0);
        std::iota(b.begin(), b.end(), 0);

        HPX_TEST(hpx::equal(policy, a.begin(), a.end(), b.begin()));
        HPX_TEST(hpx::equal(policy, a.begin(), a.end(), b.begin(), b.end()));

        auto const r = hpx::mismatch(policy, a.begin(), a.end(), b.begin());
        HPX_TEST(r.first == a.end() && r.second == b.end());
        auto const r2 =
            hpx::mismatch(policy, a.begin(), a.end(), b.begin(), b.end());
        HPX_TEST(r2.first == a.end() && r2.second == b.end());

        HPX_TEST(hpx::adjacent_find(policy, a.begin(), a.end()) == a.end());

        if (size != 0)
        {
            HPX_TEST(hpx::find_end(policy, a.begin(), a.end(), b.begin(),
                         b.end()) == a.begin());
        }
    }
}

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy>
void test_zip_kernels(ExPolicy policy)
{
    test_short_ranges(policy);
    test_equal(policy);
    test_mismatch(policy);
    test_find_end(policy);
    test_adjacent_find(policy);
    test_replace_copy(policy);

    test_predicate(policy, std::equal_to<int>());
    test_predicate(policy, std::equal_to<>());
    test_predicate(policy, std::ranges::equal_to());
    test_predicate(policy, scalar_equal());
    test_predicate(policy, [](int lhs, int rhs) { return lhs == rhs; });
    test_range_predicates(policy);
}

int hpx_main()
{
    test_zip_kernels(hpx::execution::simd);
    test_zip_kernels(hpx::execution::par_simd);

    // several partitions that start at different alignments (the chunk size
    // is not a multiple of the number of lanes)
    test_zip_kernels(hpx::execution::par_simd.with(
        hpx::execution::experimental::static_chunk_size(lanes + 3),
        hpx::execution::experimental::num_cores(4)));

    // a predicate that takes the native packs only: the scalar loop
    {
        std::vector<int> a(16 * lanes + 3);
        std::iota(a.begin(), a.end(), 0);
        std::vector<int> b = a;
        HPX_TEST(hpx::equal(hpx::execution::fixed_size_simd<2>, a.begin(),
            a.end(), b.begin(), native_equal{}));
        b[a.size() / 2] = -1;
        HPX_TEST(hpx::mismatch(hpx::execution::fixed_size_simd<2>, a.begin(),
                     a.end(), b.begin(), native_equal{})
                     .first == a.begin() + a.size() / 2);
    }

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
