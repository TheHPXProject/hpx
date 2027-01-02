//  Copyright (c) 2014-2017 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>

#include <cstddef>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "transform_tests.hpp"

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_transform()
{
    using namespace hpx::execution;

    test_transform(IteratorTag());
    test_transform(seq, IteratorTag());
    test_transform(par, IteratorTag());

    test_transform_async(seq(task), IteratorTag());
    test_transform_async(par(task), IteratorTag());
}

void transform_test()
{
    test_transform<std::random_access_iterator_tag>();
    test_transform<std::forward_iterator_tag>();
}

template <typename IteratorTag>
void test_transform_exception()
{
    using namespace hpx::execution;

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_transform_exception(IteratorTag());
    test_transform_exception(seq, IteratorTag());
    test_transform_exception(par, IteratorTag());

    test_transform_exception_async(seq(task), IteratorTag());
    test_transform_exception_async(par(task), IteratorTag());
}

void transform_exception_test()
{
    test_transform_exception<std::random_access_iterator_tag>();
    test_transform_exception<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_transform_bad_alloc()
{
    using namespace hpx::execution;

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_transform_bad_alloc(seq, IteratorTag());
    test_transform_bad_alloc(par, IteratorTag());

    test_transform_bad_alloc_async(seq(task), IteratorTag());
    test_transform_bad_alloc_async(par(task), IteratorTag());
}

void transform_bad_alloc_test()
{
    test_transform_bad_alloc<std::random_access_iterator_tag>();
    test_transform_bad_alloc<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);

    transform_test();
    transform_exception_test();
    transform_bad_alloc_test();
    return hpx::local::finalize();
}

struct gh8638_proxy_ref
{
    int* p;
};

struct gh8638_proxy_iter
{
    using iterator_category = std::random_access_iterator_tag;
    using value_type = int;
    using difference_type = std::ptrdiff_t;
    using pointer = int*;
    using reference = gh8638_proxy_ref;

    int* p = nullptr;
    gh8638_proxy_ref operator*() const
    {
        return gh8638_proxy_ref{p};
    }
    gh8638_proxy_ref operator[](difference_type n) const
    {
        return gh8638_proxy_ref{p + n};
    }
    gh8638_proxy_iter& operator++()
    {
        ++p;
        return *this;
    }
    gh8638_proxy_iter operator++(int)
    {
        auto t = *this;
        ++p;
        return t;
    }
    gh8638_proxy_iter& operator--()
    {
        --p;
        return *this;
    }
    gh8638_proxy_iter operator--(int)
    {
        auto t = *this;
        --p;
        return t;
    }
    gh8638_proxy_iter& operator+=(difference_type n)
    {
        p += n;
        return *this;
    }
    gh8638_proxy_iter& operator-=(difference_type n)
    {
        p -= n;
        return *this;
    }
    friend gh8638_proxy_iter operator+(gh8638_proxy_iter it, difference_type n)
    {
        return {it.p + n};
    }
    friend gh8638_proxy_iter operator+(difference_type n, gh8638_proxy_iter it)
    {
        return {it.p + n};
    }
    friend gh8638_proxy_iter operator-(gh8638_proxy_iter it, difference_type n)
    {
        return {it.p - n};
    }
    friend difference_type operator-(gh8638_proxy_iter a, gh8638_proxy_iter b)
    {
        return a.p - b.p;
    }
    friend bool operator==(gh8638_proxy_iter a, gh8638_proxy_iter b)
    {
        return a.p == b.p;
    }
    friend bool operator!=(gh8638_proxy_iter a, gh8638_proxy_iter b)
    {
        return a.p != b.p;
    }
    friend bool operator<(gh8638_proxy_iter a, gh8638_proxy_iter b)
    {
        return a.p < b.p;
    }
    friend bool operator>(gh8638_proxy_iter a, gh8638_proxy_iter b)
    {
        return a.p > b.p;
    }
    friend bool operator<=(gh8638_proxy_iter a, gh8638_proxy_iter b)
    {
        return a.p <= b.p;
    }
    friend bool operator>=(gh8638_proxy_iter a, gh8638_proxy_iter b)
    {
        return a.p >= b.p;
    }
};

template <typename It>
concept gh8638_can_transform = requires(It it, int* out) {
    hpx::transform(hpx::execution::par, it, it, out, [](auto&&) { return 0; });
};
template <typename It>
concept gh8638_can_equal =
    requires(It it) { hpx::equal(hpx::execution::par, it, it, it); };
template <typename It>
concept gh8638_can_copy =
    requires(It it, int* out) { hpx::copy(hpx::execution::par, it, it, out); };
template <typename It>
concept gh8638_can_transform_binary = requires(It it, int* out) {
    hpx::transform(
        hpx::execution::par, it, it, it, out, [](auto&&, auto&&) { return 0; });
};
template <typename It>
concept gh8638_can_transform_binary_nopol = requires(It it, int* out) {
    hpx::transform(it, it, it, out, [](auto&&, auto&&) { return 0; });
};
template <typename It>
concept gh8638_can_equal_4 =
    requires(It it) { hpx::equal(hpx::execution::par, it, it, it, it); };
template <typename It>
concept gh8638_can_equal_nopol = requires(It it) { hpx::equal(it, it, it); };
template <typename It>
concept gh8638_can_equal_4_nopol =
    requires(It it) { hpx::equal(it, it, it, it); };
template <typename It>
concept gh8638_can_copy_nopol =
    requires(It it, int* out) { hpx::copy(it, it, out); };
template <typename It>
concept gh8638_can_copy_n =
    requires(It it, int* out) { hpx::copy_n(hpx::execution::par, it, 1, out); };
template <typename It>
concept gh8638_can_copy_n_nopol =
    requires(It it, int* out) { hpx::copy_n(it, 1, out); };
template <typename It>
concept gh8638_can_copy_if_nopol = requires(It it, int* out) {
    hpx::copy_if(it, it, out, [](auto&&) { return true; });
};
static_assert(!gh8638_can_transform<gh8638_proxy_iter>);
static_assert(!gh8638_can_transform_binary<gh8638_proxy_iter>);
static_assert(!gh8638_can_transform_binary_nopol<gh8638_proxy_iter>);
static_assert(!gh8638_can_equal<gh8638_proxy_iter>);
static_assert(!gh8638_can_equal_4<gh8638_proxy_iter>);
static_assert(!gh8638_can_equal_nopol<gh8638_proxy_iter>);
static_assert(!gh8638_can_equal_4_nopol<gh8638_proxy_iter>);
static_assert(!gh8638_can_copy<gh8638_proxy_iter>);
static_assert(!gh8638_can_copy_nopol<gh8638_proxy_iter>);
template <typename It>
concept gh8638_can_copy_to_vec_bool = requires(It first, It last,
    std::vector<bool>::iterator dest) { hpx::copy(first, last, dest); };
static_assert(gh8638_can_copy_to_vec_bool<bool*>);
static_assert(!gh8638_can_copy_n<gh8638_proxy_iter>);
static_assert(!gh8638_can_copy_n_nopol<gh8638_proxy_iter>);
static_assert(!gh8638_can_copy_if_nopol<gh8638_proxy_iter>);
template <typename Out>
concept gh8638_can_transform_out_seq = requires(int* first, Out out) {
    hpx::transform(
        hpx::execution::seq, first, first, out, [](int x) { return x; });
};
template <typename Out>
concept gh8638_can_transform_out_par = requires(int* first, Out out) {
    hpx::transform(
        hpx::execution::par, first, first, out, [](int x) { return x; });
};
template <typename Out>
concept gh8638_can_transform_out_nopol = requires(int* first, Out out) {
    hpx::transform(first, first, out, [](int x) { return x; });
};
template <typename Out>
concept gh8638_can_transform_binary_out_par = requires(int* first, Out out) {
    hpx::transform(hpx::execution::par, first, first, first, out,
        [](int a, int b) { return a + b; });
};
static_assert(
    gh8638_can_transform_out_seq<std::back_insert_iterator<std::vector<int>>>);
static_assert(gh8638_can_transform_out_nopol<
    std::back_insert_iterator<std::vector<int>>>);
static_assert(
    !gh8638_can_transform_out_par<std::back_insert_iterator<std::vector<int>>>);
static_assert(!gh8638_can_transform_binary_out_par<
    std::back_insert_iterator<std::vector<int>>>);
static_assert(!gh8638_can_transform_out_seq<std::istream_iterator<int>>);
static_assert(gh8638_can_transform<int*>);
static_assert(gh8638_can_equal<int*>);
static_assert(gh8638_can_copy<int*>);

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
