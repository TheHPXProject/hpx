//  Copyright (c) 2014-2020 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/numeric.hpp>

#include <climits>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <list>
#include <numeric>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "reduce_tests.hpp"

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_reduce1()
{
    using namespace hpx::execution;

    test_reduce1(IteratorTag());
    test_reduce1(seq, IteratorTag());
    test_reduce1(par, IteratorTag());

    test_reduce1_async(seq(task), IteratorTag());
    test_reduce1_async(par(task), IteratorTag());
}

void reduce_test1()
{
    test_reduce1<std::random_access_iterator_tag>();
    test_reduce1<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_reduce2()
{
    using namespace hpx::execution;

    test_reduce2(IteratorTag());
    test_reduce2(seq, IteratorTag());
    test_reduce2(par, IteratorTag());

    test_reduce2_async(seq(task), IteratorTag());
    test_reduce2_async(par(task), IteratorTag());
}

void reduce_test2()
{
    test_reduce2<std::random_access_iterator_tag>();
    test_reduce2<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_reduce3()
{
    using namespace hpx::execution;

    test_reduce3(IteratorTag());
    test_reduce3(seq, IteratorTag());
    test_reduce3(par, IteratorTag());

    test_reduce3_async(seq(task), IteratorTag());
    test_reduce3_async(par(task), IteratorTag());
}

void reduce_test3()
{
    test_reduce3<std::random_access_iterator_tag>();
    test_reduce3<std::forward_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_reduce_exception()
{
    using namespace hpx::execution;

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_reduce_exception(seq, IteratorTag());
    test_reduce_exception(par, IteratorTag());

    test_reduce_exception_async(seq(task), IteratorTag());
    test_reduce_exception_async(par(task), IteratorTag());
}

void reduce_exception_test()
{
    test_reduce_exception<std::random_access_iterator_tag>();
    test_reduce_exception<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_reduce_bad_alloc()
{
    using namespace hpx::execution;

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_reduce_bad_alloc(seq, IteratorTag());
    test_reduce_bad_alloc(par, IteratorTag());

    test_reduce_bad_alloc_async(seq(task), IteratorTag());
    test_reduce_bad_alloc_async(par(task), IteratorTag());
}

void reduce_bad_alloc_test()
{
    test_reduce_bad_alloc<std::random_access_iterator_tag>();
    test_reduce_bad_alloc<std::forward_iterator_tag>();
}

struct reduce_minmax_6647
{
    std::pair<int, int> operator()(
        std::pair<int, int> lhs, std::pair<int, int> rhs) const
    {
        return {lhs.first < rhs.first ? lhs.first : rhs.first,
            lhs.second < rhs.second ? rhs.second : lhs.second};
    }
    std::pair<int, int> operator()(std::pair<int, int> lhs, int rhs) const
    {
        return (*this)(lhs, std::pair<int, int>{rhs, rhs});
    }
    std::pair<int, int> operator()(int lhs, std::pair<int, int> rhs) const
    {
        return (*this)(std::pair<int, int>{lhs, lhs}, rhs);
    }
    std::pair<int, int> operator()(int lhs, int rhs) const
    {
        return (*this)(
            std::pair<int, int>{lhs, lhs}, std::pair<int, int>{rhs, rhs});
    }
};

void test_reduce_minmax_not_convertible_to_T()
{
    for (int i = 0; i != 4; ++i)
    {
        std::vector<int> c{3, 1, 4, 1, 5, 9, 2, 6};
        auto const r = hpx::reduce(hpx::execution::par, c.begin(), c.end(),
            std::pair<int, int>{INT_MAX, INT_MIN}, reduce_minmax_6647{});
        HPX_TEST_EQ(r.first, 1);
        HPX_TEST_EQ(r.second, 9);

        std::vector<int> one{7};
        auto const s = hpx::reduce(hpx::execution::par, one.begin(), one.end(),
            std::pair<int, int>{0, 3}, reduce_minmax_6647{});
        HPX_TEST_EQ(s.first, 0);
        HPX_TEST_EQ(s.second, 7);

        std::vector<int> empty;
        auto const e =
            hpx::reduce(hpx::execution::par, empty.begin(), empty.end(),
                std::pair<int, int>{INT_MAX, INT_MIN}, reduce_minmax_6647{});
        HPX_TEST_EQ(e.first, INT_MAX);
        HPX_TEST_EQ(e.second, INT_MIN);
    }
}

void test_reduce_init_wider_than_value_type()
{
    for (int i = 0; i != 4; ++i)
    {
        std::vector<int> c(4, INT_MAX);
        auto const r =
            hpx::reduce(hpx::execution::par, c.begin(), c.end(), 0LL);
        HPX_TEST_EQ(r, 4LL * INT_MAX);

        std::vector<int> big(64, INT_MAX);
        auto const s =
            hpx::reduce(hpx::execution::par, big.begin(), big.end(), 0LL);
        HPX_TEST_EQ(s, 64LL * INT_MAX);
    }
}

struct reduce_non_const_op
{
    int operator()(int lhs, int rhs)
    {
        return lhs + rhs;
    }
};

void test_reduce_non_const_op()
{
    for (int i = 0; i != 4; ++i)
    {
        std::vector<int> c{1, 2, 3, 4};
        auto const r = hpx::reduce(
            hpx::execution::par, c.begin(), c.end(), 0, reduce_non_const_op{});
        HPX_TEST_EQ(r, 10);
    }
}

// The fold of the chunk results calls the reduction the way the chunks do:
// through a member function pointer, with the accumulated value as an lvalue
// and the result as a const lvalue for a reduction that takes its first
// argument by non-const lvalue reference, and with a reduction that returns
// a reference to one of its arguments.
struct reduce_member_sum
{
    int value = 0;

    reduce_member_sum combine(reduce_member_sum const& rhs) const
    {
        return reduce_member_sum{value + rhs.value};
    }
};

// an overload for rvalues whose result isn't the sum: the fold uses the other
struct reduce_void_rvalues
{
    int operator()(int const& lhs, int const& rhs) const
    {
        return lhs + rhs;
    }
    void operator()(int&&, int&&) const {}
};

// returns its first argument as an rvalue reference for rvalues: the fold
// moves the accumulated value into the reduction and gets it back
struct reduce_append
{
    std::string operator()(std::string const& lhs, std::string const& rhs) const
    {
        return lhs + rhs;
    }
    std::string&& operator()(std::string&& lhs, std::string&& rhs) const
    {
        lhs += rhs;
        return std::move(lhs);
    }
};

// returns a reference to the larger argument: the fold assigns it to the
// accumulated value before the arguments go away
struct reduce_string_max
{
    std::string const& operator()(
        std::string const& lhs, std::string const& rhs) const
    {
        // NOLINTNEXTLINE(bugprone-return-const-ref-from-parameter)
        return lhs < rhs ? rhs : lhs;
    }
};

// takes the result it adds as const, as the chunks pass it
struct reduce_const_rhs
{
    int operator()(int& lhs, int const& rhs) const
    {
        return lhs + rhs;
    }
    int operator()(int&, int&) const = delete;
};

void test_reduce_final_fold_calls()
{
    for (int i = 0; i != 4; ++i)
    {
        std::vector<reduce_member_sum> m(1000, reduce_member_sum{1});
        auto const r = hpx::reduce(hpx::execution::par, m.begin(), m.end(),
            reduce_member_sum{}, &reduce_member_sum::combine);
        HPX_TEST_EQ(r.value, 1000);

        std::vector<int> c(1000, 1);
        auto const s = hpx::reduce(hpx::execution::par, c.begin(), c.end(), 0,
            [](int& lhs, int const& rhs) { return lhs + rhs; });
        HPX_TEST_EQ(s, 1000);

        auto const t = hpx::reduce(
            hpx::execution::par, c.begin(), c.end(), 0, reduce_const_rhs{});
        HPX_TEST_EQ(t, 1000);

        std::vector<std::string> w(1000, "a");
        w[617] = "z";
        auto const u = hpx::reduce(hpx::execution::par, w.begin(), w.end(),
            std::string(), reduce_string_max{});
        HPX_TEST_EQ(u, std::string("z"));

        auto const v = hpx::reduce(
            hpx::execution::par, c.begin(), c.end(), 0, reduce_void_rvalues{});
        HPX_TEST_EQ(v, 1000);

        auto const x = hpx::reduce(hpx::execution::par, w.begin(), w.end(),
            std::string(), reduce_append{});
        HPX_TEST_EQ(x.size(), std::size_t(1000));
        HPX_TEST_EQ(x[617], 'z');

        std::vector<int> bits(1000, 0);
        bits[617] = 1;
        bool const y = hpx::reduce(hpx::execution::par, bits.begin(),
            bits.end(), false, std::logical_or<>{});
        HPX_TEST(y);
    }
}

// any reduction on floating point values
auto const plus_lambda = [](double a, double b) { return a + b; };
auto const max_lambda = [](double a, double b) { return a < b ? b : a; };

// takes a non-const lvalue, so the blocks can't give it their temporaries
struct reduce_non_const_ref
{
    double operator()(double& lhs, double const& rhs) const
    {
        return lhs + rhs;
    }
};

// the seq versions combine blocks of 4 first for any reduction on floating
// point values, sizes 0 to 9 cover the rest after the last block (all values
// and results are exact, so the order doesn't matter)
template <typename Reduce>
void test_reduce_seq_blocks(Reduce r, std::vector<double> const& c)
{
    using hpx::execution::seq;

    for (std::size_t n = 0; n <= c.size(); ++n)
    {
        auto first = c.begin();
        auto last = c.begin() + static_cast<std::ptrdiff_t>(n);

        double const result = std::accumulate(first, last, 3.0, r);
        double const result_of_squares =
            std::inner_product(first, last, first, 3.0, r, std::multiplies<>());

        HPX_TEST_EQ(hpx::reduce(seq, first, last, 3.0, r), result);
        HPX_TEST_EQ(hpx::transform_reduce(seq, first, last, 3.0, r,
                        [](double x) { return x * x; }),
            result_of_squares);
        HPX_TEST_EQ(hpx::transform_reduce(
                        seq, first, last, first, 3.0, r, std::multiplies<>()),
            result_of_squares);
    }
}

// a wrapper that declares the function it wraps
template <typename F>
struct wrapped_minus
{
    using wrapped_function_type = F;

    F const& wrapped_function() const noexcept
    {
        return f;
    }

    double operator()(double a, double b) const
    {
        return f(a, b);
    }

    F f;
};

void test_reduce_seq_blocks()
{
    using hpx::execution::seq;

    std::vector<double> c{1, 2, 3, 4, 5, 6, 7, 8, 9};
    for (std::size_t n = 0; n <= c.size(); ++n)
    {
        auto first = c.begin();
        auto last = c.begin() + static_cast<std::ptrdiff_t>(n);

        double const sum = std::accumulate(first, last, 100.0);
        double const sum_of_squares =
            std::inner_product(first, last, first, 100.0);

        HPX_TEST_EQ(hpx::reduce(seq, first, last, 100.0), sum);
        HPX_TEST_EQ(hpx::transform_reduce(seq, first, last, 100.0,
                        std::plus<>(), [](double x) { return x * x; }),
            sum_of_squares);
        HPX_TEST_EQ(hpx::transform_reduce(seq, first, last, first, 100.0),
            sum_of_squares);
    }

    // powers of two keep the products exact
    std::vector<double> const powers{0.5, 4, 2, 0.25, 8, 1, 16, 0.5, 2};
    test_reduce_seq_blocks(plus_lambda, c);
    test_reduce_seq_blocks(std::multiplies<>(), powers);
    test_reduce_seq_blocks(max_lambda, powers);

    // minus can't be regrouped, it keeps the left-to-right result
    for (std::size_t n = 0; n <= c.size(); ++n)
    {
        auto last = c.begin() + static_cast<std::ptrdiff_t>(n);
        HPX_TEST_EQ(hpx::reduce(seq, c.begin(), last, 100.0, std::minus<>()),
            std::accumulate(c.begin(), last, 100.0, std::minus<>()));
        HPX_TEST_EQ(
            hpx::reduce(seq, c.begin(), last, 100.0, std::minus<float>()),
            std::accumulate(c.begin(), last, 100.0, std::minus<float>()));

        std::minus<double> minus;
        HPX_TEST_EQ(hpx::reduce(seq, c.begin(), last, 100.0, std::ref(minus)),
            std::accumulate(c.begin(), last, 100.0, minus));
        HPX_TEST_EQ(hpx::reduce(seq, c.begin(), last, 100.0, hpx::ref(minus)),
            std::accumulate(c.begin(), last, 100.0, minus));
        HPX_TEST_EQ(hpx::reduce(seq, c.begin(), last, 100.0,
                        wrapped_minus<std::minus<float>>{}),
            std::accumulate(c.begin(), last, 100.0, std::minus<float>()));
    }

    // reduce only: transform_reduce passes temporaries to the reduction
    for (std::size_t n = 0; n <= c.size(); ++n)
    {
        auto last = c.begin() + static_cast<std::ptrdiff_t>(n);
        HPX_TEST_EQ(
            hpx::reduce(seq, c.begin(), last, 3.0, reduce_non_const_ref{}),
            std::accumulate(c.begin(), last, 3.0));
    }
}

// par reduce and both transform_reduce combine blocks of 4 in their chunks
// too, chunk sizes 1 to 9 cover every remainder after a block
template <typename ExPolicy>
void test_reduce_par_blocks(ExPolicy&& policy)
{
    for (std::size_t n : {0, 1, 5, 99, 1000, 10007})
    {
        std::vector<double> c(n);
        std::iota(c.begin(), c.end(), 1.0);

        double const sum = std::accumulate(c.begin(), c.end(), 100.0);
        double const sum_of_squares =
            std::inner_product(c.begin(), c.end(), c.begin(), 100.0);

        HPX_TEST_EQ(hpx::reduce(policy, c.begin(), c.end(), 100.0), sum);
        HPX_TEST_EQ(hpx::transform_reduce(policy, c.begin(), c.end(), 100.0,
                        std::plus<>(), [](double x) { return x * x; }),
            sum_of_squares);
        HPX_TEST_EQ(
            hpx::transform_reduce(policy, c.begin(), c.end(), c.begin(), 100.0),
            sum_of_squares);
    }
}

// c holds exact values, so that any order gives the same result
template <typename ExPolicy, typename Reduce>
void test_reduce_par_blocks(
    ExPolicy&& policy, Reduce r, std::vector<double> const& c)
{
    double const result = std::accumulate(c.begin(), c.end(), 3.0, r);
    double const result_of_squares = std::inner_product(
        c.begin(), c.end(), c.begin(), 3.0, r, std::multiplies<>());

    HPX_TEST_EQ(hpx::reduce(policy, c.begin(), c.end(), 3.0, r), result);
    HPX_TEST_EQ(hpx::transform_reduce(policy, c.begin(), c.end(), 3.0, r,
                    [](double x) { return x * x; }),
        result_of_squares);
    HPX_TEST_EQ(hpx::transform_reduce(policy, c.begin(), c.end(), c.begin(),
                    3.0, r, std::multiplies<>()),
        result_of_squares);
}

template <typename ExPolicy>
void test_reduce_par_blocks_ops(ExPolicy&& policy)
{
    std::vector<double> c(1007);
    std::iota(c.begin(), c.end(), 1.0);
    test_reduce_par_blocks(policy, plus_lambda, c);

    // products of these powers of two stay exact in any order
    std::vector<double> powers(1007);
    double const factors[] = {2, 0.5, 4, 0.25, 1};
    for (std::size_t i = 0; i != powers.size(); ++i)
    {
        powers[i] = factors[i % 5];
    }
    test_reduce_par_blocks(policy, std::multiplies<>(), powers);

    // the maximum is somewhere in the middle
    for (std::size_t i = 0; i != c.size(); ++i)
    {
        c[i] = static_cast<double>((i * 37) % 1009);
    }
    test_reduce_par_blocks(policy, max_lambda, c);

    // reduce only: transform_reduce passes temporaries to the reduction
    HPX_TEST_EQ(
        hpx::reduce(policy, c.begin(), c.end(), 3.0, reduce_non_const_ref{}),
        std::accumulate(c.begin(), c.end(), 3.0));
}

void test_reduce_par_blocks()
{
    using hpx::execution::par;
    using hpx::execution::experimental::static_chunk_size;

    test_reduce_par_blocks(par);
    test_reduce_par_blocks_ops(par);
    for (std::size_t chunk_size = 1; chunk_size <= 9; ++chunk_size)
    {
        test_reduce_par_blocks(par.with(static_chunk_size(chunk_size)));
        test_reduce_par_blocks_ops(par.with(static_chunk_size(chunk_size)));
    }
}

// these give the same result with and without the blocks
struct convert_const_only
{
    double operator()(double const& x) const
    {
        return 2 * x;
    }
    double operator()(double&) const = delete;
};

// gives another value for a non-const element
struct convert_by_reference_kind
{
    double operator()(double& x) const
    {
        return 2 * x;
    }
    double operator()(double const& x) const
    {
        return x;
    }
};

struct value_holder
{
    double value;
};

// ends a range at the first 0
struct end_at_zero
{
    friend bool operator==(std::vector<double>::const_iterator it, end_at_zero)
    {
        return *it == 0.0;
    }
};

// conversions and init types, with and without the blocks
void test_reduce_seq_conversions()
{
    using hpx::execution::seq;

    std::vector<double> c{1, 2, 3, 4, 5, 6, 7, 8, 9};

    // a conversion which takes only const arguments
    std::list<double> l{1, 2, 3, 4, 5};
    HPX_TEST_EQ(hpx::transform_reduce(seq, l.begin(), l.end(), 0.0,
                    std::plus<>(), convert_const_only{}),
        30.0);
    HPX_TEST_EQ(hpx::transform_reduce(seq, c.begin(), c.end(), 0.0,
                    std::plus<>(), convert_const_only{}),
        90.0);

    // the conversion gets const elements, as before
    HPX_TEST_EQ(hpx::transform_reduce(seq, c.begin(), c.end(), 0.0,
                    std::plus<>(), convert_by_reference_kind{}),
        45.0);

    // hpx::reference_wrapper elements with a pointer to member
    std::vector<value_holder> values{{1}, {2}, {3}, {4}, {5}};
    std::vector<hpx::reference_wrapper<value_holder>> refs(
        values.begin(), values.end());
    HPX_TEST_EQ(hpx::transform_reduce(seq, refs.begin(), refs.end(), 0.0,
                    std::plus<>(), &value_holder::value),
        15.0);

    // elements which are converted to a narrower init type one by one
    std::vector<double> d(8, 1.5);
    HPX_TEST_EQ(
        hpx::reduce(seq, d.begin(), d.begin() + 4, 16, std::multiplies<>()),
        81);
    HPX_TEST_EQ(hpx::reduce(seq, d.begin(), d.end(), 0, std::plus<>()), 8);

    // float elements are added in double, the type of init
    std::vector<float> f{16777216.f, 1.f, 1.f, 1.f, 1.f};
    HPX_TEST_EQ(hpx::reduce(seq, f.begin(), f.end(), 0.0) - 16777216.0, 4.0);

    // double elements are added to a float init one by one, each 1 is lost
    std::vector<double> g{16777216.0, 1.0, 1.0, 1.0, 1.0};
    HPX_TEST_EQ(hpx::reduce(seq, g.begin(), g.end(), 0.f), 16777216.f);

    // signed integers keep adding in order, so this doesn't overflow
    auto plus_no_overflow = [](int a, int b) {
        std::int64_t const sum = std::int64_t(a) + b;
        HPX_TEST(sum >= INT_MIN && sum <= INT_MAX);
        return static_cast<int>(sum);
    };
    std::vector<int> ints{INT_MAX, INT_MAX, 0, 0, 0};
    HPX_TEST_EQ(
        hpx::reduce(seq, ints.begin(), ints.end(), -INT_MAX, plus_no_overflow),
        INT_MAX);

    // an end which can't be subtracted from the iterator
    std::vector<double> z{1, 2, 3, 4, 5, 0};
    HPX_TEST_EQ(
        hpx::ranges::reduce(seq, z.cbegin(), end_at_zero{}, 0.0, plus_lambda),
        15.0);
}

// generic reductions which add to their first argument, as master accepts
auto const accumulate_lvalue = [](auto& acc, auto const& x) {
    acc += x;
    return acc;
};
auto const accumulate_forwarding = [](auto&& acc, auto&& x) {
    acc += x;
    return acc;
};

template <typename T, typename ExPolicy>
void test_reduce_accumulating(ExPolicy&& policy)
{
    for (std::size_t n : {0, 1, 5, 9, 1007})
    {
        std::vector<T> c(n);
        std::iota(c.begin(), c.end(), T(1));

        T const sum = std::accumulate(c.begin(), c.end(), T(3));
        T const sum_of_squares =
            std::inner_product(c.begin(), c.end(), c.begin(), T(3));

        HPX_TEST_EQ(
            hpx::reduce(policy, c.begin(), c.end(), T(3), accumulate_lvalue),
            sum);
        HPX_TEST_EQ(hpx::reduce(policy, c.begin(), c.end(), T(3),
                        accumulate_forwarding),
            sum);

        // accumulate_lvalue doesn't compile with transform_reduce
        HPX_TEST_EQ(hpx::transform_reduce(policy, c.begin(), c.end(), T(3),
                        accumulate_forwarding, [](T x) { return x * x; }),
            sum_of_squares);
        HPX_TEST_EQ(hpx::transform_reduce(policy, c.begin(), c.end(), c.begin(),
                        T(3), accumulate_forwarding, std::multiplies<>()),
            sum_of_squares);
    }
}

void test_reduce_accumulating()
{
    using hpx::execution::par;
    using hpx::execution::seq;

    test_reduce_accumulating<int>(seq);
    test_reduce_accumulating<int>(par);
    test_reduce_accumulating<double>(seq);
    test_reduce_accumulating<double>(par);
}

// a reducer which needs a std::string as second argument, the plain loop
// never calls it with two values of init's type
void test_reduce_element_only_op()
{
    using hpx::execution::seq;

    std::vector<std::string> const c{"ab", "cde", "f", "ghij", "k"};
    std::size_t size = 0;
    for (auto const& s : c)
        size += s.size();

    auto const add_size = [](auto& acc, auto const& x) {
        return acc + x.size();
    };
    HPX_TEST_EQ(
        hpx::reduce(seq, c.begin(), c.end(), std::size_t(0), add_size), size);
    HPX_TEST_EQ(hpx::reduce(seq, c.begin(), c.end(), 0.0, add_size),
        static_cast<double>(size));
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = std::random_device{}();
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    reduce_test1();
    reduce_test2();
    reduce_test3();
    test_reduce_minmax_not_convertible_to_T();
    test_reduce_init_wider_than_value_type();
    test_reduce_non_const_op();
    test_reduce_final_fold_calls();
    test_reduce_seq_blocks();
    test_reduce_par_blocks();
    test_reduce_seq_conversions();
    test_reduce_accumulating();
    test_reduce_element_only_op();

    reduce_exception_test();
    reduce_bad_alloc_test();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // add command line option which controls the random number generator seed
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");
    // By default this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
