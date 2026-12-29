//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The elements of a std::vector<bool> share words: the parallel algorithms that
// write them must do so on one thread. Each algorithm is compared with its
// sequential std version, in chunks that don't end at the end of a word.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>
#include <hpx/parallel/algorithms/detail/shared_elements.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <ranges>
#include <utility>
#include <vector>

namespace ex = hpx::execution::experimental;

using bools = std::vector<bool>;

constexpr std::size_t size = 20011;
constexpr std::size_t third = size / 3;

unsigned int seed = std::random_device{}();

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

using bool_iterator = bools::iterator;
static_assert(detail::has_shared_elements_v<bool_iterator>);
static_assert(
    detail::has_shared_elements_v<std::reverse_iterator<bool_iterator>>);
static_assert(detail::has_shared_elements_v<
    hpx::util::zip_iterator<std::vector<int>::iterator, bool_iterator>>);
static_assert(!detail::has_shared_elements_v<bools::const_iterator>);
static_assert(!detail::has_shared_elements_v<std::vector<char>::iterator>);
static_assert(!detail::has_shared_elements_v<bool*>);
static_assert(!detail::has_shared_elements_v<bool>);
static_assert(!detail::has_shared_elements_v<hpx::util::zip_iterator<
        std::vector<int>::iterator, bools::const_iterator>>);

// Only the elements an algorithm writes matter, not those it reads.
template <typename Algorithm, typename... Args>
constexpr bool one_thread = detail::writes_shared_memory_v<Algorithm::writes,
    typename Algorithm::result_type, Args...>;

using chars = std::vector<char>::iterator;
template <typename In, typename Out>
using in_out = hpx::parallel::util::in_out_result<In, Out>;

static_assert(one_thread<detail::copy<in_out<chars, bool_iterator>>, chars,
    chars, bool_iterator>);
static_assert(!one_thread<detail::copy<in_out<bool_iterator, chars>>,
    bool_iterator, bool_iterator, chars>);
static_assert(one_thread<detail::fill<bool_iterator>, bool_iterator,
    bool_iterator, bool>);
static_assert(!one_thread<detail::fill<chars>, chars, chars, bool>);
static_assert(!one_thread<detail::find<bool_iterator>, bool_iterator,
    bool_iterator, bool>);
static_assert(!one_thread<detail::for_each<bool_iterator>, bool_iterator,
    bool_iterator, std::negate<>>);

///////////////////////////////////////////////////////////////////////////////
bools random_bools(std::size_t const count, unsigned int const offset)
{
    std::mt19937 gen(seed + offset);
    bools result(count);
    std::generate(result.begin(), result.end(), [&] { return gen() % 2 == 0; });
    return result;
}

// Runs the parallel algorithm on copies of data a few times, the race doesn't
// show in each run.
template <typename Parallel, typename Sequential>
void test(bools const& data, Parallel&& parallel, Sequential&& sequential)
{
    bools expected = data;
    sequential(expected);
    for (int i = 0; i != 5; ++i)
    {
        bools result = data;
        parallel(result);
        HPX_TEST(result == expected);
    }
}

template <typename Policy>
void test_outputs(Policy const& policy)
{
    bools const a = random_bools(size, 1);
    bools const b = random_bools(size, 2);
    bools const none(2 * size);
    auto const f = a.begin();
    auto const l = a.end();
    auto const negate = std::logical_not<>();
    auto const is_set = [](bool const x) { return x; };
    std::bit_xor<> const op;

    test(
        b, [&](bools& r) { hpx::copy(policy, f, l, r.begin()); },
        [&](bools& r) { std::copy(f, l, r.begin()); });
    test(
        b, [&](bools& r) { hpx::copy_n(policy, f, size, r.begin()); },
        [&](bools& r) { std::copy(f, l, r.begin()); });
    test(
        b, [&](bools& r) { hpx::move(policy, f, l, r.begin()); },
        [&](bools& r) { std::copy(f, l, r.begin()); });
    test(
        none, [&](bools& r) { hpx::copy_if(policy, f, l, r.begin(), is_set); },
        [&](bools& r) { std::copy_if(f, l, r.begin(), is_set); });
    test(
        b, [&](bools& r) { hpx::transform(policy, f, l, r.begin(), negate); },
        [&](bools& r) { std::transform(f, l, r.begin(), negate); });
    test(
        b,
        [&](bools& r) {
            hpx::transform(policy, f, l, b.begin(), r.begin(), op);
        },
        [&](bools& r) { std::transform(f, l, b.begin(), r.begin(), op); });
    test(
        b,
        [&](bools& r) {
            hpx::replace_copy_if(policy, f, l, r.begin(), negate, true);
        },
        [&](bools& r) { std::replace_copy_if(f, l, r.begin(), negate, true); });
    test(
        b, [&](bools& r) { hpx::reverse_copy(policy, f, l, r.begin()); },
        [&](bools& r) { std::reverse_copy(f, l, r.begin()); });
    test(
        b,
        [&](bools& r) { hpx::rotate_copy(policy, f, f + third, l, r.begin()); },
        [&](bools& r) { std::rotate_copy(f, f + third, l, r.begin()); });
    test(
        none,
        [&](bools& r) { hpx::remove_copy(policy, f, l, r.begin(), false); },
        [&](bools& r) { std::remove_copy(f, l, r.begin(), false); });
    test(
        none, [&](bools& r) { hpx::unique_copy(policy, f, l, r.begin()); },
        [&](bools& r) { std::unique_copy(f, l, r.begin()); });
    test(
        none,
        [&](bools& r) {
            hpx::partition_copy(
                policy, f, l, r.begin(), r.begin() + size, is_set);
        },
        [&](bools& r) {
            std::partition_copy(f, l, r.begin(), r.begin() + size, is_set);
        });
    test(
        b,
        [&](bools& r) {
            hpx::adjacent_difference(policy, f, l, r.begin(), op);
        },
        [&](bools& r) { std::adjacent_difference(f, l, r.begin(), op); });
    test(
        b,
        [&](bools& r) {
            hpx::exclusive_scan(policy, f, l, r.begin(), true, op);
        },
        [&](bools& r) { std::exclusive_scan(f, l, r.begin(), true, op); });
    test(
        b, [&](bools& r) { hpx::inclusive_scan(policy, f, l, r.begin(), op); },
        [&](bools& r) { std::inclusive_scan(f, l, r.begin(), op); });
    test(
        b,
        [&](bools& r) {
            hpx::transform_inclusive_scan(
                policy, f, l, r.begin(), op, negate, true);
        },
        [&](bools& r) {
            std::transform_inclusive_scan(f, l, r.begin(), op, negate, true);
        });

    // sorted ranges
    bools s1(size);
    bools s2(size);
    std::fill(s1.begin() + third, s1.end(), true);
    std::fill(s2.begin() + 2 * third, s2.end(), true);
    test(
        none,
        [&](bools& r) {
            hpx::merge(
                policy, s1.begin(), s1.end(), s2.begin(), s2.end(), r.begin());
        },
        [&](bools& r) {
            std::merge(s1.begin(), s1.end(), s2.begin(), s2.end(), r.begin());
        });
    test(
        none,
        [&](bools& r) {
            hpx::set_union(
                policy, s1.begin(), s1.end(), s2.begin(), s2.end(), r.begin());
        },
        [&](bools& r) {
            std::set_union(
                s1.begin(), s1.end(), s2.begin(), s2.end(), r.begin());
        });
    test(
        none,
        [&](bools& r) {
            hpx::set_symmetric_difference(
                policy, s1.begin(), s1.end(), s2.begin(), s2.end(), r.begin());
        },
        [&](bools& r) {
            std::set_symmetric_difference(
                s1.begin(), s1.end(), s2.begin(), s2.end(), r.begin());
        });
}

// a projection that doesn't accept a const bool&
struct mutable_projection
{
    bool operator()(bools::reference x) const
    {
        return x;
    }
    bool operator()(bool& x) const
    {
        return x;
    }
    bool operator()(bool const&) const = delete;
};

template <typename Policy>
void test_in_place(Policy const& policy)
{
    bools const a = random_bools(size, 3);
    bools const b = random_bools(size, 4);
    auto const always = [] { return true; };
    auto const is_set = [](bool const x) { return x; };

    test(
        a, [&](bools& r) { hpx::fill(policy, r.begin() + 1, r.end(), true); },
        [&](bools& r) { std::fill(r.begin() + 1, r.end(), true); });
    test(
        a,
        [&](bools& r) { hpx::fill_n(policy, r.begin() + 1, size - 9, true); },
        [&](bools& r) { std::fill_n(r.begin() + 1, size - 9, true); });
    test(
        a, [&](bools& r) { hpx::generate(policy, r.begin(), r.end(), always); },
        [&](bools& r) { std::fill(r.begin(), r.end(), true); });
    test(
        a, [&](bools& r) { hpx::generate_n(policy, r.begin(), size, always); },
        [&](bools& r) { std::fill(r.begin(), r.end(), true); });
    test(
        a,
        [&](bools& r) {
            hpx::replace(policy, r.begin(), r.end(), true, false);
        },
        [&](bools& r) { std::fill(r.begin(), r.end(), false); });
    test(
        a, [&](bools& r) { hpx::reverse(policy, r.begin(), r.end()); },
        [&](bools& r) { std::reverse(r.begin(), r.end()); });
    test(
        a,
        [&](bools& r) {
            hpx::rotate(policy, r.begin(), r.begin() + third, r.end());
        },
        [&](bools& r) { std::rotate(r.begin(), r.begin() + third, r.end()); });

    // (what the shifts leave at the other end is unspecified)
    test(
        a,
        [&](bools& r) {
            hpx::shift_left(policy, r.begin(), r.end(), 5);
            r.resize(size - 5);
        },
        [&](bools& r) { r.erase(r.begin(), r.begin() + 5); });
    test(
        a,
        [&](bools& r) {
            hpx::shift_right(policy, r.begin(), r.end(), 5);
            r.erase(r.begin(), r.begin() + 5);
        },
        [&](bools& r) { r.resize(size - 5); });
    test(
        a,
        [&](bools& r) {
            r.erase(hpx::remove(policy, r.begin(), r.end(), false), r.end());
        },
        [&](bools& r) {
            r.erase(std::remove(r.begin(), r.end(), false), r.end());
        });
    test(
        a,
        [&](bools& r) {
            hpx::stable_partition(policy, r.begin(), r.end(), is_set);
        },
        [&](bools& r) { std::stable_partition(r.begin(), r.end(), is_set); });

    test(
        a,
        [&](bools& r) {
            hpx::replace_if(policy, r.begin(), r.end(), is_set, false);
        },
        [&](bools& r) { std::fill(r.begin(), r.end(), false); });

    // all of these sort a std::vector<bool>
    auto const sort = [](bools& r) { std::sort(r.begin(), r.end()); };
    auto const half = size / 2;
    test(a, [&](bools& r) { hpx::sort(policy, r.begin(), r.end()); }, sort);
    test(
        a, [&](bools& r) { hpx::stable_sort(policy, r.begin(), r.end()); },
        sort);
    test(
        a,
        [&](bools& r) {
            hpx::partial_sort(policy, r.begin(), r.end(), r.end());
        },
        sort);
    test(
        a,
        [&](bools& r) {
            hpx::partition(policy, r.begin(), r.end(), std::logical_not<>());
        },
        sort);
    test(
        a,
        [&](bools& r) {
            std::sort(r.begin(), r.begin() + half);
            std::sort(r.begin() + half, r.end());
            hpx::inplace_merge(policy, r.begin(), r.begin() + half, r.end());
        },
        sort);
    test(
        a,
        [&](bools& r) {
            hpx::make_heap(policy, r.begin(), r.end());
            HPX_TEST(std::is_heap(r.begin(), r.end()));
            std::sort(r.begin(), r.end());
        },
        sort);
    test(
        a,
        [&](bools& r) {
            hpx::nth_element(policy, r.begin(), r.begin() + half, r.end());
            HPX_TEST(r[half] ?
                    std::all_of(r.begin() + half, r.end(), is_set) :
                    std::none_of(r.begin(), r.begin() + half, is_set));
            std::sort(r.begin(), r.end());
        },
        sort);

    test(
        a,
        [&](bools& r) {
            hpx::ranges::nth_element(policy, r.begin(), r.begin() + half,
                r.end(), std::less<>(), mutable_projection{});
            std::sort(r.begin(), r.end());
        },
        sort);
    test(
        a,
        [&](bools& r) {
            hpx::radix_sort(policy, r.begin(), r.end(),
                [](bool const x) { return static_cast<int>(x); });
        },
        sort);

    // (both ranges are written)
    test(
        a,
        [&](bools& r) {
            bools other = b;
            hpx::swap_ranges(policy, r.begin(), r.end(), other.begin());
            HPX_TEST(other == a);
        },
        [&](bools& r) { r = b; });
}

// iterators that lead to a std::vector<bool>
template <typename Policy>
void test_adapted(Policy const& policy)
{
    bools const a = random_bools(size, 5);

    test(
        bools(size),
        [&](bools& r) { hpx::copy(policy, a.begin(), a.end(), r.rbegin()); },
        [&](bools& r) { std::copy(a.begin(), a.end(), r.rbegin()); });

    std::vector<int> numbers(size);
    std::iota(numbers.begin(), numbers.end(), 0);
    test(
        bools(size),
        [&](bools& r) {
            std::vector<int> n(size);
            auto const in = hpx::util::zip_iterator(numbers.begin(), a.begin());
            hpx::copy(policy, in, in + size,
                hpx::util::zip_iterator(n.begin(), r.begin()));
            HPX_TEST(n == numbers);
        },
        [&](bools& r) { r = a; });

    // the iterators of this view have the proxy as their value type
    test(
        a,
        [&](bools& r) {
            auto view = r | std::views::transform([](auto x) { return x; });
            static_assert(
                detail::has_shared_elements_v<decltype(view.begin())>);
            hpx::fill(policy, view.begin(), view.end(), true);
        },
        [&](bools& r) { std::fill(r.begin(), r.end(), true); });
}

// The result of a task policy is still a future, that of a scheduler a sender.
void test_asynchronous()
{
    bools const a = random_bools(size, 6);

    test(
        bools(size),
        [&](bools& r) {
            hpx::future<bools::iterator> f =
                hpx::copy(hpx::execution::par(hpx::execution::task)
                              .with(ex::static_chunk_size(37)),
                    a.begin(), a.end(), r.begin());
            HPX_TEST(f.get() == r.end());
        },
        [&](bools& r) { r = a; });

    test(
        a,
        [&](bools& r) {
            auto const policy =
                ex::explicit_scheduler_executor(ex::thread_pool_scheduler());
            hpx::this_thread::experimental::sync_wait(
                ex::just(r.begin(), r.end(), true) |
                hpx::fill(
                    hpx::execution::par(hpx::execution::task).on(policy)));
        },
        [&](bools& r) { std::fill(r.begin(), r.end(), true); });
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();
    std::cout << "using seed: " << seed << std::endl;

    auto const test_all = [](auto const& policy) {
        test_outputs(policy);
        test_in_place(policy);
        test_adapted(policy);
    };
    using namespace hpx::execution;
    test_all(par.with(ex::static_chunk_size(37)));
    test_all(par_unseq);
    test_all(par.on(parallel_executor()).with(ex::static_chunk_size(37)));

    test_asynchronous();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.os_threads=all"};
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
