//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks the timing that functions give for the types of their arguments
// (hpx::traits::get_task_timing_for). The trait is specialized here for all
// functions: one that has no size, time or bytes takes 0.5 ns for any
// arguments. A loop with such a body then runs as one with timed_task(body,
// 0.5 ns) would (see task_sizes_timed.cpp), while what a function is given
// otherwise wins. The specialization compiles the call it is asked about, so
// that the algorithms have to ask with the types they call the function with,
// and it counts how often it is asked, which must not happen for functions
// that are called with vector packs or that run a whole chunk of a loop.
//
// The test runs on 4 worker threads, with a minimal chunk time of 1 us and
// one chunk per core: a core is given 1000 nano iterations, 2000 of 0.5 ns.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/memory.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <list>
#include <mutex>
#include <set>
#include <string>
#include <type_traits>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using hpx::chrono::picoseconds;
using hpx::threads::task_size;

namespace {

    constexpr picoseconds estimate(500);

    // how often the specialization below was asked
    std::atomic<std::size_t> asked(0);
}    // namespace

template <typename F, typename... Args>
    requires(std::is_same_v<F, std::remove_cvref_t<F>> &&
        !hpx::traits::wrapping_function<F>)
struct hpx::traits::get_task_timing_for<F, Args...>
{
    [[nodiscard]] static hpx::threads::task_size_and_time call(
        F const& f) noexcept
    {
        static_assert(hpx::is_invocable_v<F&, Args...>,
            "the function can't be called with these arguments");

        ++asked;
        hpx::threads::task_size_and_time timing;
        timing.size = hpx::traits::get_task_size_for<F, Args...>::call(f);
        timing.time = hpx::traits::get_task_time<F>::call(f);
        timing.core_cost = hpx::traits::get_task_core_cost<F>::call(f);
        if (timing.size == task_size::unknown && timing.time.count() == 0)
        {
            timing.size = task_size::nano;
            timing.time = estimate;
        }
        return timing;
    }
};

namespace {

    using par = hpx::execution::parallel_policy;

    auto const increment = [](double& d) { d += 1.0; };
    auto const generic_increment = [](auto& d) { d += 1.0; };

    // The timing the algorithms read for a call of their function
    void test_calls()
    {
        namespace pd = hpx::parallel::detail;

        hpx::threads::task_size_and_time const call =
            pd::task_size_of_call<par, double&>(increment);
        HPX_TEST(call.size == task_size::nano);
        HPX_TEST_EQ(call.time.count(), estimate.count());

        hpx::threads::task_size_and_time const generic_call =
            pd::task_size_of_call<par, double&>(generic_increment);
        HPX_TEST(generic_call.size == task_size::nano);
        HPX_TEST_EQ(generic_call.time.count(), estimate.count());

        // a call without arguments
        hpx::threads::task_size_and_time const generator =
            pd::task_size_of_call<par>([] { return 42; });
        HPX_TEST_EQ(generator.time.count(), estimate.count());

        // a size or a time given to the function wins
        hpx::threads::task_size_and_time const large =
            pd::task_size_of_call<par, double&>(hpx::large_task(increment));
        HPX_TEST(large.size == task_size::large);
        HPX_TEST_EQ(large.time.count(), 0);

        hpx::threads::task_size_and_time const timed =
            pd::task_size_of_call<par, double&>(
                hpx::timed_task(increment, picoseconds(250)));
        HPX_TEST_EQ(timed.time.count(), 250);

        // an element passed through a projection has no type to ask with
        asked = 0;
        hpx::threads::task_size_and_time const projected =
            pd::task_size_of_call<par, pd::unknown_task_size_argument>(
                generic_increment);
        HPX_TEST(projected.size == task_size::unknown);
        HPX_TEST_EQ(projected.time.count(), 0);
        HPX_TEST_EQ(asked.load(), std::size_t(0));
    }

    // The chunker is given a function that runs a whole chunk. It is not asked
    // with the arguments of an iteration, which it doesn't have.
    void test_chunk_functions()
    {
        asked = 0;

        auto const chunk = [](double* first, std::size_t const size) {
            std::fill_n(first, size, 1.0);
        };
        auto const sized = hpx::threads::detail::with_task_size_of(
            [](std::size_t) { return std::size_t(0); }, chunk);
        using sized_type = std::decay_t<decltype(sized)>;

        HPX_TEST(hpx::traits::get_task_size<sized_type>::call(sized) ==
            task_size::unknown);
        HPX_TEST_EQ(
            hpx::traits::get_task_time<sized_type>::call(sized).count(), 0);

        // algorithms that call no function of the user for an element
        std::vector<std::string> const from(1000, "a string");
        std::vector<std::string> to(from.size());
        hpx::copy(hpx::execution::par, from.begin(), from.end(), to.begin());
        HPX_TEST(from == to);
        hpx::destroy(hpx::execution::par, to.begin(), to.end());
        hpx::uninitialized_copy(
            hpx::execution::par, from.begin(), from.end(), to.begin());
        HPX_TEST(from == to);

        HPX_TEST_EQ(asked.load(), std::size_t(0));
    }

    // A function that may be called with vector packs also without a
    // vectorizing policy isn't asked, it keeps the size it has otherwise
    void test_simd_safe()
    {
        namespace pd = hpx::parallel::detail;

        asked = 0;
        auto const positive =
            hpx::simd_safe([](auto const& d) { return d > 0.0; });
        hpx::threads::task_size_and_time const call =
            pd::task_size_of_call<par, double const&>(positive);
        HPX_TEST(call.size == task_size::nano);
        HPX_TEST_EQ(call.time.count(), 0);

        std::vector<double> const v(1001, 1.0);
        HPX_TEST_EQ(
            hpx::count_if(hpx::execution::par, v.begin(), v.end(), positive),
            static_cast<std::ptrdiff_t>(v.size()));
        HPX_TEST_EQ(asked.load(), std::size_t(0));
    }

    // for_loop calls its body with an lvalue for iterators that are not random
    // access: this generic one doesn't compile for a value
    void test_loop_variable()
    {
        std::list<double> v(100, 0.0);
        auto const increment_element = [](std::list<double>::iterator& it) {
            *it += 1.0;
        };
        hpx::experimental::for_loop(
            hpx::execution::par, v.begin(), v.end(), [&](auto&& it) {
                increment_element(std::forward<decltype(it)>(it));
            });
        hpx::experimental::for_loop(hpx::execution::par(hpx::execution::task),
            v.begin(), v.end(),
            [&](auto&& it) {
                increment_element(std::forward<decltype(it)>(it));
            })
            .get();
        HPX_TEST(
            std::all_of(v.begin(), v.end(), [](double d) { return d == 2.0; }));
    }

    struct element
    {
        int& get()
        {
            return value;
        }

        int value = 1;
    };

    // The functions are asked about the calls the algorithms make: these
    // generic ones compile only for the arguments of these calls
    void test_argument_types()
    {
        // the result so far is a variable of the loop, the elements are const
        std::vector<int> ones(1000, 1);
        auto const add = [](auto& sum, auto& i) {
            static_assert(
                std::is_const_v<std::remove_reference_t<decltype(i)>>);
            return sum += i;
        };
        HPX_TEST_EQ(
            hpx::reduce(hpx::execution::par, ones.begin(), ones.end(), 0, add),
            1000);

        // these compare copies of the elements
        std::vector<element> const v(1000);
        auto const less = [](auto&& a, auto&& b) { return a.get() < b.get(); };
        HPX_TEST(hpx::min_element(hpx::execution::par, v.begin(), v.end(),
                     less) == v.begin());
        HPX_TEST(hpx::max_element(hpx::execution::par, v.begin(), v.end(),
                     less) == v.begin());
        auto const minmax =
            hpx::minmax_element(hpx::execution::par, v.begin(), v.end(), less);
        HPX_TEST(minmax.min == v.begin());
        HPX_TEST(minmax.max == v.end() - 1);

        std::vector<element> kept(v.size());
        HPX_TEST(hpx::unique_copy(hpx::execution::par, v.begin(), v.end(),
                     kept.begin(), [](auto&& last, auto&& next) {
                         return last.get() == next.value;
                     }) == kept.begin() + 1);

        std::vector<element> w(1000);
        HPX_TEST(hpx::find_first_of(hpx::execution::par, v.begin(), v.end(),
                     w.begin(), w.begin() + 2, [](auto&& a, auto&& b) {
                         return a.get() == b.get();
                     }) == v.begin());

        // the quicksort compares the elements in place
        w.back().value = 0;
        hpx::ranges::sort(hpx::execution::par, w, std::less<>(),
            [](element& e) { return e.value; });
        HPX_TEST_EQ(w.front().value, 0);
    }

    template <typename... Args>
    struct type_list
    {
    };

    // The types of the arguments a function was called with, or asked about
    template <bool Called>
    class argument_types
    {
    public:
        template <typename... Args>
        void add()
        {
            // noted once, which keeps the calls of a sort short
            static std::atomic<int> noted_for(0);
            int const algorithm = algorithm_.load();
            if (noted_for.load() != algorithm)
            {
                std::lock_guard<std::mutex> l(mtx_);
                types_.emplace(typeid(type_list<Args&&...>));
                noted_for = algorithm;
            }
        }

        // for the next algorithm
        void clear()
        {
            types_.clear();
            ++algorithm_;
        }

        [[nodiscard]] std::set<std::type_index> const& types() const
        {
            return types_;
        }

    private:
        std::atomic<int> algorithm_{1};
        std::mutex mtx_;
        std::set<std::type_index> types_;
    };

    argument_types<true> types_called;
    argument_types<false> types_asked;

    // A function that notes the types of its arguments
    template <typename F>
    struct noting
    {
        template <typename... Ts>
            requires(std::is_invocable_v<F const&, Ts...>)
        decltype(auto) operator()(Ts&&... ts) const
        {
            types_called.add<Ts...>();
            return f(std::forward<Ts>(ts)...);
        }

        F f;
    };

    template <typename F>
    noting(F) -> noting<F>;
}    // namespace

template <typename F, typename... Args>
struct hpx::traits::get_task_timing_for<noting<F>, Args...>
{
    [[nodiscard]] static hpx::threads::task_size_and_time call(
        noting<F> const&) noexcept
    {
        types_asked.add<Args...>();
        return {task_size::nano, estimate};
    }
};

namespace {

    template <std::size_t Rank>
    struct cube_extents
    {
        [[nodiscard]] static constexpr std::size_t extent(std::size_t) noexcept
        {
            return 10;
        }
    };

    // for_each_index splits the first extent of this mapping
    template <std::size_t Rank>
    struct right_mapping
    {
        using index_type = int;
        using extents_type = cube_extents<Rank>;

        [[nodiscard]] static constexpr std::size_t rank() noexcept
        {
            return Rank;
        }

        [[nodiscard]] static constexpr extents_type extents() noexcept
        {
            return {};
        }
    };

    // and the last one of this mapping
    template <std::size_t Rank>
    struct left_mapping : right_mapping<Rank>
    {
        [[nodiscard]] static constexpr std::size_t stride(
            std::size_t const r) noexcept
        {
            return r == 0 ? 1 : 10 * stride(r - 1);
        }
    };

    // The algorithms ask a function about calls they make
    template <typename Run>
    void check_calls(char const* algorithm, Run&& run)
    {
        types_called.clear();
        types_asked.clear();
        run(hpx::execution::par.with(
            hpx::execution::experimental::static_chunk_size(100)));

        HPX_TEST_MSG(!types_asked.types().empty(), algorithm);
        for (std::type_index const type : types_asked.types())
        {
            HPX_TEST_MSG(types_called.types().count(type) != 0,
                std::string(algorithm) + " asks for " + type.name());
        }
    }

    void test_asks_for_calls_made()
    {
        std::vector<int> v(1000);
        for (std::size_t i = 0; i != v.size(); ++i)
            v[i] = static_cast<int>(i % 7);
        std::vector<int> const c = v;
        std::vector<int> sorted = v;
        std::sort(sorted.begin(), sorted.end());
        std::vector<int> d(2 * v.size());

        noting const element{[](auto&& i) { (void) i; }};
        noting const is_odd{[](auto&& i) { return i % 2 != 0; }};
        noting const is_int{[](auto&& i) { return i >= 0; }};
        noting const negate{[](auto&& i) { return -i; }};
        noting const equal{[](auto&& a, auto&& b) { return a == b; }};
        noting const less{[](auto&& a, auto&& b) { return a < b; }};
        noting const add{[](auto&& a, auto&& b) { return a + b; }};

        // the function is called for each element
        check_calls("for_each", [&](auto policy) {
            hpx::for_each(policy, v.begin(), v.end(), element);
        });
        check_calls("for_each, const elements", [&](auto policy) {
            hpx::for_each(policy, c.begin(), c.end(), element);
        });
        check_calls("for_each_n", [&](auto policy) {
            hpx::for_each_n(policy, v.begin(), v.size(), element);
        });
        check_calls("for_loop", [&](auto policy) {
            hpx::experimental::for_loop(policy, 0, 1000, element);
        });
        // as a value, not as the variable of the loop
        HPX_TEST_EQ(types_asked.types().count(typeid(type_list<int&&>)),
            std::size_t(1));
        check_calls("for_loop, iterators", [&](auto policy) {
            hpx::experimental::for_loop(policy, v.begin(), v.end(), element);
        });
        std::list<int> l(v.begin(), v.end());
        check_calls("for_loop, forward iterators", [&](auto policy) {
            hpx::experimental::for_loop(policy, l.begin(), l.end(), element);
        });
        check_calls("generate", [&](auto policy) {
            hpx::generate(policy, d.begin(), d.end(), noting{[] { return 1; }});
        });
        check_calls("transform", [&](auto policy) {
            hpx::transform(policy, v.begin(), v.end(), d.begin(), negate);
        });
        check_calls("transform, two ranges", [&](auto policy) {
            hpx::transform(
                policy, v.begin(), v.end(), c.begin(), d.begin(), add);
        });

        // each index
        noting const index{[](auto&&... is) { ((void) is, ...); }};
        check_calls("for_each_index, one extent", [&](auto policy) {
            hpx::experimental::for_each_index(
                policy, right_mapping<1>(), index);
        });
        check_calls("for_each_index, layout_right", [&](auto policy) {
            hpx::experimental::for_each_index(
                policy, right_mapping<3>(), index);
        });
        check_calls("for_each_index, layout_left", [&](auto policy) {
            hpx::experimental::for_each_index(policy, left_mapping<3>(), index);
        });

        // predicates
        check_calls("all_of", [&](auto policy) {
            HPX_TEST(hpx::all_of(policy, v.begin(), v.end(), is_int));
        });
        check_calls("count_if", [&](auto policy) {
            HPX_TEST_EQ(hpx::count_if(policy, v.begin(), v.end(), is_int),
                static_cast<std::ptrdiff_t>(v.size()));
        });
        check_calls("find_if", [&](auto policy) {
            HPX_TEST(hpx::find_if(policy, v.begin(), v.end(), is_odd) ==
                v.begin() + 1);
        });
        check_calls("find_first_of", [&](auto policy) {
            HPX_TEST(hpx::find_first_of(policy, v.begin(), v.end(), c.begin(),
                         c.begin() + 2, equal) == v.begin());
        });
        check_calls("find_end", [&](auto policy) {
            HPX_TEST(hpx::find_end(policy, v.begin(), v.end(), c.begin(),
                         c.begin() + 2, equal) != v.end());
        });
        check_calls("search", [&](auto policy) {
            HPX_TEST(hpx::search(policy, v.begin(), v.end(), c.begin(),
                         c.begin() + 2, equal) == v.begin());
        });
        check_calls("adjacent_find", [&](auto policy) {
            HPX_TEST(hpx::adjacent_find(policy, v.begin(), v.end(), equal) ==
                v.end());
        });
        check_calls("equal", [&](auto policy) {
            HPX_TEST(hpx::equal(policy, v.begin(), v.end(), c.begin(), equal));
        });
        check_calls("mismatch", [&](auto policy) {
            HPX_TEST(hpx::mismatch(policy, v.begin(), v.end(), c.begin(), equal)
                         .first == v.end());
        });
        check_calls("lexicographical_compare", [&](auto policy) {
            HPX_TEST(!hpx::lexicographical_compare(
                policy, v.begin(), v.end(), c.begin(), c.end(), less));
        });
        check_calls("copy_if", [&](auto policy) {
            hpx::copy_if(policy, v.begin(), v.end(), d.begin(), is_odd);
        });
        check_calls("replace_if", [&](auto policy) {
            std::vector<int> w = v;
            hpx::replace_if(policy, w.begin(), w.end(), is_odd, 0);
        });
        check_calls("remove_if", [&](auto policy) {
            std::vector<int> w = v;
            hpx::remove_if(policy, w.begin(), w.end(), is_odd);
        });
        check_calls("unique", [&](auto policy) {
            std::vector<int> w = sorted;
            HPX_TEST(hpx::unique(policy, w.begin(), w.end(), equal) ==
                w.begin() + 7);
        });
        check_calls("unique_copy", [&](auto policy) {
            HPX_TEST(hpx::unique_copy(policy, sorted.begin(), sorted.end(),
                         d.begin(), equal) == d.begin() + 7);
        });
        check_calls("partition_copy", [&](auto policy) {
            hpx::partition_copy(policy, v.begin(), v.end(), d.begin(),
                d.begin() + 1000, is_odd);
        });
        check_calls("is_partitioned", [&](auto policy) {
            HPX_TEST(hpx::is_partitioned(policy, v.begin(), v.end(), is_int));
        });

        // comparisons
        check_calls("is_sorted", [&](auto policy) {
            HPX_TEST(
                hpx::is_sorted(policy, sorted.begin(), sorted.end(), less));
        });
        check_calls("is_heap", [&](auto policy) {
            std::vector<int> heap = v;
            std::make_heap(heap.begin(), heap.end());
            HPX_TEST(hpx::is_heap(policy, heap.begin(), heap.end(), less));
        });
        check_calls("min_element", [&](auto policy) {
            HPX_TEST(hpx::min_element(policy, v.begin(), v.end(), less) ==
                v.begin());
        });
        check_calls("max_element", [&](auto policy) {
            HPX_TEST_EQ(*hpx::max_element(policy, v.begin(), v.end(), less), 6);
        });
        check_calls("minmax_element", [&](auto policy) {
            HPX_TEST_EQ(
                *hpx::minmax_element(policy, v.begin(), v.end(), less).max, 6);
        });
        check_calls("merge", [&](auto policy) {
            hpx::merge(policy, sorted.begin(), sorted.end(), sorted.begin(),
                sorted.end(), d.begin(), less);
            HPX_TEST(std::is_sorted(d.begin(), d.end()));
        });

        check_calls("sort", [&](auto policy) {
            // long enough for the parallel sort
            std::vector<int> w(200000);
            for (std::size_t i = 0; i != w.size(); ++i)
                w[i] = static_cast<int>((i * 7919) % 100003);
            hpx::sort(policy, w.begin(), w.end(), less);
            HPX_TEST(std::is_sorted(w.begin(), w.end()));
        });

        // reductions and scans; the sums have another type than the elements,
        // so that each step of a scan calls add with other types
        std::vector<long> sums(v.size());
        check_calls("reduce", [&](auto policy) {
            HPX_TEST_EQ(hpx::reduce(policy, v.begin(), v.end(), 0, add), 2997);
        });
        check_calls("transform_reduce", [&](auto policy) {
            HPX_TEST_EQ(hpx::transform_reduce(policy, v.begin(), v.end(), 0,
                            std::plus<>(), negate),
                -2997);
        });
        check_calls("inclusive_scan", [&](auto policy) {
            hpx::inclusive_scan(
                policy, c.begin(), c.end(), sums.begin(), add, 0L);
            HPX_TEST_EQ(sums[999], 2997L);
        });
        check_calls("inclusive_scan, no initial value", [&](auto policy) {
            hpx::inclusive_scan(policy, c.begin(), c.end(), d.begin(), add);
            HPX_TEST_EQ(d[999], 2997);
        });
        check_calls("exclusive_scan", [&](auto policy) {
            hpx::exclusive_scan(
                policy, c.begin(), c.end(), sums.begin(), 0L, add);
            HPX_TEST_EQ(sums[999], 2997L - c[999]);
        });
        check_calls("transform_inclusive_scan", [&](auto policy) {
            hpx::transform_inclusive_scan(
                policy, c.begin(), c.end(), sums.begin(), add, negate, 0L);
            HPX_TEST_EQ(sums[999], -2997L);
        });
        check_calls("transform_exclusive_scan", [&](auto policy) {
            hpx::transform_exclusive_scan(
                policy, c.begin(), c.end(), sums.begin(), 0L, add, negate);
            HPX_TEST_EQ(sums[999], c[999] - 2997L);
        });
        check_calls("adjacent_difference", [&](auto policy) {
            hpx::adjacent_difference(policy, v.begin(), v.end(), d.begin(),
                noting{[](auto&& a, auto&& b) { return a - b; }});
        });
    }

#if defined(HPX_HAVE_DATAPAR)
    // The vectorizing policies call the function with vector packs, and with
    // the elements that don't fill one: the function isn't asked for either
    template <typename ExPolicy>
    void test_vectorizing_policy(ExPolicy const& policy)
    {
        namespace pd = hpx::parallel::detail;

        asked = 0;
        hpx::threads::task_size_and_time const call =
            pd::task_size_of_call<ExPolicy, double&>(generic_increment);
        HPX_TEST(call.size == task_size::unknown);
        HPX_TEST_EQ(call.time.count(), 0);

        // the size given to the function is still used
        hpx::threads::task_size_and_time const nano =
            pd::task_size_of_call<ExPolicy, double&>(
                hpx::nano_task(generic_increment));
        HPX_TEST(nano.size == task_size::nano);

        // not a multiple of the size of a pack
        std::vector<double> v(1001, 1.0), w(1001, 0.0);

        hpx::for_each(policy, v.begin(), v.end(), generic_increment);
        hpx::for_each_n(policy, v.begin(), v.size(), generic_increment);
        hpx::experimental::for_loop(policy, 0, 1001, [&](auto i) {
            for (std::size_t e = 0; e != hpx::parallel::traits::size(i); ++e)
                v[hpx::parallel::traits::get(i, e)] += 1.0;
        });
        hpx::transform(policy, v.begin(), v.end(), w.begin(),
            [](auto& d) { return d + 1.0; });
        hpx::transform(policy, v.begin(), v.end(), w.begin(), w.begin(),
            [](auto& d, auto& e) { return d + e; });
        HPX_TEST(
            std::all_of(w.begin(), w.end(), [](double d) { return d == 9.0; }));
        HPX_TEST_EQ(hpx::count_if(policy, w.begin(), w.end(),
                        [](auto const& d) { return d == 9.0; }),
            static_cast<std::ptrdiff_t>(w.size()));

        HPX_TEST_EQ(asked.load(), std::size_t(0));
    }
#endif

    struct recorded
    {
        std::size_t cores = 0;
        std::size_t chunk_size = 0;
    };

    struct recording_parameters
      : hpx::execution::experimental::task_size_chunk_size
    {
        explicit recording_parameters(recorded* out) noexcept
          : task_size_chunk_size(1us, 1)
          , out_(out)
        {
        }

        template <typename Executor>
        void collect_execution_parameters(Executor&&, std::size_t,
            std::size_t const cores, std::size_t,
            std::size_t const chunk_size) const noexcept
        {
            out_->cores = cores;
            out_->chunk_size = chunk_size;
        }

        recorded* out_;
    };
}    // namespace

template <>
struct hpx::execution::experimental::is_executor_parameters<
    recording_parameters> : std::true_type
{
};

namespace {

    constexpr std::size_t count = 4000;

    // The split of the loop for the given cores (on 4 workers) and the
    // minimal iterations of a chunk (1 us of them), on the workers this run
    // has: a CI runner may give the test fewer than 4.
    template <typename Run>
    void check_split(
        Run&& run, std::size_t const cores, std::size_t const min_iterations)
    {
        // par on the parallel executor, whose chunking the checks describe
        // (see task_sizes_timed.cpp)
        recorded result;
        auto policy =
            hpx::execution::par.on(hpx::execution::parallel_executor())
                .with(recording_parameters(&result));
        run(policy);

        std::size_t const available = (std::max) (std::size_t(1),
            hpx::execution::experimental::processing_units_count(
                hpx::execution::parallel_executor()));
        std::size_t const expected_cores = (std::min) (cores, available);
        std::size_t const expected_chunk = expected_cores <= 1 ?
            count :
            (std::max) ((count + expected_cores - 1) / expected_cores,
                min_iterations);

        HPX_TEST_EQ(result.cores, expected_cores);
        HPX_TEST_EQ(result.chunk_size, expected_chunk);
    }

    void test_loops()
    {
        std::vector<double> v(count, 0.0);

        // 0.5 ns: two cores of 2000 iterations
        check_split(
            [&](auto& policy) {
                hpx::for_each(policy, v.begin(), v.end(), increment);
            },
            2, 2000);
        check_split(
            [&](auto& policy) {
                hpx::for_each_n(policy, v.begin(), v.size(), generic_increment);
            },
            2, 2000);
        check_split(
            [&](auto& policy) {
                hpx::transform(policy, v.begin(), v.end(), v.begin(),
                    [](double d) { return d + 1.0; });
            },
            2, 2000);
        check_split(
            [&](auto& policy) {
                hpx::experimental::for_loop(policy, std::size_t(0), v.size(),
                    [&v](auto const i) { v[i] += 1.0; });
            },
            2, 2000);
        HPX_TEST(
            std::all_of(v.begin(), v.end(), [](double d) { return d == 4.0; }));

        // a size and a time given to the body win: a nano body takes 4 cores
        // of 1000, one of 0.25 ns a single core
        check_split(
            [&](auto& policy) {
                hpx::for_each(
                    policy, v.begin(), v.end(), hpx::nano_task(increment));
            },
            4, 1000);
        check_split(
            [&](auto& policy) {
                hpx::for_each(policy, v.begin(), v.end(),
                    hpx::timed_task(increment, picoseconds(250)));
            },
            1, count);

        // a builtin operation keeps the time of its bytes: adding two doubles
        // into a third moves 24 bytes, 0.75 ns at 16 bytes per ns, three
        // cores of 1334 iterations
        std::vector<double> a(count, 1.0), b(count, 2.0), c(count, 0.0);
        check_split(
            [&](auto& policy) {
                hpx::transform(policy, a.begin(), a.end(), b.begin(), c.begin(),
                    std::plus<>());
            },
            3, 1334);
        HPX_TEST_EQ(c[count - 1], 3.0);
    }

    int hpx_main(int, char**)
    {
        // the time of the bytes of builtin operations at copy_bytes_per_ns
        // for every footprint, whatever the caches (see task_sizes_timed.cpp)
        hpx::execution::experimental::detail::set_memory_rates({});

        test_calls();
        test_chunk_functions();
        test_simd_safe();
        test_loop_variable();
        test_argument_types();
        test_asks_for_calls_made();
#if defined(HPX_HAVE_DATAPAR)
        test_vectorizing_policy(hpx::execution::simd);
        test_vectorizing_policy(hpx::execution::par_simd);
#endif
        test_loops();
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    // an entry of the parallel executor replaces its default costs, whose
    // start cost would run these short loops on one core (see
    // task_sizes_timed.cpp)
    hpx::local::init_params params;
    params.cfg = {"hpx.task_size_chunk_size.parallel.min_chunk_time_us!=1"};
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, params), 0);
    return hpx::util::report_errors();
}
