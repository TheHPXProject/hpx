//  Copyright (c) 2015 Grant Mercer
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <numeric>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "test_utils.hpp"

///////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

template <typename Iterator>
struct throwing_sentinel
{
    throwing_sentinel() = default;

    explicit throwing_sentinel(Iterator) {}

    friend bool operator==(Iterator const&, throwing_sentinel const&)
    {
        throw std::runtime_error("test");
    }

    friend bool operator==(throwing_sentinel const&, Iterator const&)
    {
        throw std::runtime_error("test");
    }

    friend bool operator!=(Iterator const&, throwing_sentinel const&)
    {
        throw std::runtime_error("test");
    }

    friend bool operator!=(throwing_sentinel const&, Iterator const&)
    {
        throw std::runtime_error("test");
    }
};

///////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_make_heap1(IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(10007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), 0);

    hpx::ranges::make_heap(
        iterator(hpx::util::begin(c)), iterator(hpx::util::end(c)));

    HPX_TEST_EQ(std::is_heap(hpx::util::begin(c), hpx::util::end(c)), true);
}

template <typename ExPolicy, typename IteratorTag>
void test_make_heap1(ExPolicy&& policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(10007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), 0);

    hpx::ranges::make_heap(
        policy, iterator(hpx::util::begin(c)), iterator(hpx::util::end(c)));

    HPX_TEST_EQ(std::is_heap(hpx::util::begin(c), hpx::util::end(c)), true);
}

template <typename ExPolicy, typename IteratorTag>
void test_make_heap_async1(ExPolicy&& p, IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(10007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), 0);

    auto test = hpx::ranges::make_heap(
        p, iterator(hpx::util::begin(c)), iterator(hpx::util::end(c)));

    test.get();

    HPX_TEST_EQ(std::is_heap(hpx::util::begin(c), hpx::util::end(c)), true);
}

template <typename IteratorTag>
void test_make_heap1()
{
    using namespace hpx::execution;

    test_make_heap1(IteratorTag());

    test_make_heap1(seq, IteratorTag());
    test_make_heap1(par, IteratorTag());
    test_make_heap1(par_unseq, IteratorTag());

    test_make_heap_async1(seq(task), IteratorTag());
    test_make_heap_async1(par(task), IteratorTag());
}

void make_heap_test1()
{
    test_make_heap1<std::random_access_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
void test_make_heap_sentinel()
{
    using iterator = test::test_iterator<std::vector<std::size_t>::iterator,
        std::random_access_iterator_tag>;
    using test_vector = test::test_sentinel_container<std::vector<std::size_t>,
        std::random_access_iterator_tag>;

    for (std::size_t const size :
        {std::size_t{0}, std::size_t{1}, std::size_t{10007}})
    {
        test_vector c(size);
        std::iota(c.base().begin(), c.base().end(), 0);

        iterator const result = hpx::ranges::make_heap(c);

        HPX_TEST(result == iterator(c.base().end()));
        HPX_TEST(std::is_heap(c.base().begin(), c.base().end()));
    }
}

template <typename ExPolicy>
void test_make_heap_sentinel(ExPolicy policy)
{
    using iterator = test::test_iterator<std::vector<std::size_t>::iterator,
        std::random_access_iterator_tag>;
    using test_vector = test::test_sentinel_container<std::vector<std::size_t>,
        std::random_access_iterator_tag>;

    for (std::size_t const size :
        {std::size_t{0}, std::size_t{1}, std::size_t{10007}})
    {
        test_vector c(size);
        std::iota(c.base().begin(), c.base().end(), 0);

        iterator const result = hpx::ranges::make_heap(policy, c);

        HPX_TEST(result == iterator(c.base().end()));
        HPX_TEST(std::is_heap(c.base().begin(), c.base().end()));
    }
}

template <typename ExPolicy>
void test_make_heap_sentinel_async(ExPolicy policy)
{
    using iterator = test::test_iterator<std::vector<std::size_t>::iterator,
        std::random_access_iterator_tag>;
    using test_vector = test::test_sentinel_container<std::vector<std::size_t>,
        std::random_access_iterator_tag>;

    for (std::size_t const size :
        {std::size_t{0}, std::size_t{1}, std::size_t{10007}})
    {
        test_vector c(size);
        std::iota(c.base().begin(), c.base().end(), 0);

        iterator const result = hpx::ranges::make_heap(policy, c).get();

        HPX_TEST(result == iterator(c.base().end()));
        HPX_TEST(std::is_heap(c.base().begin(), c.base().end()));
    }
}

void make_heap_sentinel_test()
{
    using namespace hpx::execution;

    test_make_heap_sentinel();
    test_make_heap_sentinel(seq);
    test_make_heap_sentinel(par);
    test_make_heap_sentinel_async(seq(task));
    test_make_heap_sentinel_async(par(task));
}

template <typename ExPolicy>
void test_make_heap_sentinel_exception(ExPolicy policy)
{
    using iterator = test::test_iterator<std::vector<std::size_t>::iterator,
        std::random_access_iterator_tag>;

    std::vector<std::size_t> c(2);
    bool caught_exception = false;
    bool returned_from_algorithm = false;

    try
    {
        iterator const first(c.begin());
        throwing_sentinel<iterator> const last(iterator(c.end()));

        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            auto result = hpx::ranges::make_heap(policy, first, last);
            returned_from_algorithm = true;
            result.get();
        }
        else
        {
            hpx::ranges::make_heap(policy, first, last);
        }
        HPX_TEST(false);
    }
    catch (hpx::exception_list const&)
    {
        caught_exception = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(returned_from_algorithm);
    }
}

void make_heap_sentinel_exception_test()
{
    using namespace hpx::execution;

    test_make_heap_sentinel_exception(par);
    test_make_heap_sentinel_exception(par(task));
}

///////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_make_heap2(IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(25);
    std::iota(hpx::util::begin(c), hpx::util::end(c), 0);

    hpx::ranges::make_heap(iterator(hpx::util::begin(c)),
        iterator(hpx::util::end(c)), std::greater<std::size_t>());

    HPX_TEST_EQ(std::is_heap(hpx::util::begin(c), hpx::util::end(c),
                    std::greater<std::size_t>()),
        true);
}

template <typename ExPolicy, typename IteratorTag>
void test_make_heap2(ExPolicy&& policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(25);
    std::iota(hpx::util::begin(c), hpx::util::end(c), 0);

    hpx::ranges::make_heap(policy, iterator(hpx::util::begin(c)),
        iterator(hpx::util::end(c)), std::greater<std::size_t>());

    HPX_TEST_EQ(std::is_heap(hpx::util::begin(c), hpx::util::end(c),
                    std::greater<std::size_t>()),
        true);
}

template <typename ExPolicy, typename IteratorTag>
void test_make_heap_async2(ExPolicy&& p, IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::test_iterator<base_iterator, IteratorTag> iterator;

    std::vector<std::size_t> c(10007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), 0);

    hpx::future<void> test =
        hpx::ranges::make_heap(p, iterator(hpx::util::begin(c)),
            iterator(hpx::util::end(c)), std::greater<std::size_t>());

    test.wait();
    HPX_TEST_EQ(std::is_heap(hpx::util::begin(c), hpx::util::end(c),
                    std::greater<std::size_t>()),
        true);
}

template <typename IteratorTag>
void test_make_heap2()
{
    using namespace hpx::execution;

    test_make_heap2(IteratorTag());

    test_make_heap2(seq, IteratorTag());
    test_make_heap2(par, IteratorTag());
    test_make_heap2(par_unseq, IteratorTag());

    test_make_heap_async2(seq(task), IteratorTag());
    test_make_heap_async2(par(task), IteratorTag());
}

void make_heap_test2()
{
    test_make_heap2<std::random_access_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_make_heap_exception(IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::decorated_iterator<base_iterator, IteratorTag>
        decorated_iterator;
    std::vector<std::size_t> c(10007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), gen());

    bool caught_exception = false;
    try
    {
        hpx::ranges::make_heap(decorated_iterator(hpx::util::begin(c),
                                   []() { throw std::runtime_error("test"); }),
            decorated_iterator(hpx::util::end(c)));
        HPX_TEST(false);
    }
    catch (hpx::exception_list const&)
    {
        caught_exception = true;
        //test::test_num_exceptions<ExPolicy, IteratorTag>::call(policy, e);
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

template <typename ExPolicy, typename IteratorTag>
void test_make_heap_exception(ExPolicy&& policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::decorated_iterator<base_iterator, IteratorTag>
        decorated_iterator;
    std::vector<std::size_t> c(10007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), gen());

    bool caught_exception = false;
    try
    {
        hpx::ranges::make_heap(policy,
            decorated_iterator(hpx::util::begin(c),
                []() { throw std::runtime_error("test"); }),
            decorated_iterator(hpx::util::end(c)));
        HPX_TEST(false);
    }
    catch (hpx::exception_list const&)
    {
        caught_exception = true;
        //test::test_num_exceptions<ExPolicy, IteratorTag>::call(policy, e);
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

template <typename ExPolicy, typename IteratorTag>
void test_make_heap_exception_async(ExPolicy&& p, IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::decorated_iterator<base_iterator, IteratorTag>
        decorated_iterator;

    std::vector<std::size_t> c(10007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), gen());

    bool caught_exception = false;
    bool returned_from_algorithm = false;
    try
    {
        hpx::future<void> f = hpx::ranges::make_heap(p,
            decorated_iterator(hpx::util::begin(c),
                []() { throw std::runtime_error("test"); }),
            decorated_iterator(hpx::util::end(c)));
        returned_from_algorithm = true;
        f.get();

        HPX_TEST(false);
    }
    catch (hpx::exception_list const&)
    {
        caught_exception = true;
        //test::test_num_exceptions<ExPolicy, IteratorTag>::call(policy, e);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
    HPX_TEST(caught_exception);
    HPX_TEST(returned_from_algorithm);
}

template <typename IteratorTag>
void test_make_heap_exception()
{
    using namespace hpx::execution;

    test_make_heap_exception(IteratorTag());

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_make_heap_exception(seq, IteratorTag());
    test_make_heap_exception(par, IteratorTag());

    test_make_heap_exception_async(seq(task), IteratorTag());
    test_make_heap_exception_async(par(task), IteratorTag());
}

void make_heap_exception_test()
{
    test_make_heap_exception<std::random_access_iterator_tag>();
}

//////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_make_heap_bad_alloc(IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::decorated_iterator<base_iterator, IteratorTag>
        decorated_iterator;

    std::vector<std::size_t> c(100007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), gen());

    bool caught_bad_alloc = false;
    try
    {
        hpx::ranges::make_heap(decorated_iterator(hpx::util::begin(c),
                                   []() { throw std::bad_alloc(); }),
            decorated_iterator(hpx::util::end(c)));
        HPX_TEST(false);
    }
    catch (std::bad_alloc const&)
    {
        caught_bad_alloc = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_bad_alloc);
}

template <typename ExPolicy, typename IteratorTag>
void test_make_heap_bad_alloc(ExPolicy&& policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::decorated_iterator<base_iterator, IteratorTag>
        decorated_iterator;

    std::vector<std::size_t> c(100007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), gen());

    bool caught_bad_alloc = false;
    try
    {
        hpx::ranges::make_heap(policy,
            decorated_iterator(
                hpx::util::begin(c), []() { throw std::bad_alloc(); }),
            decorated_iterator(hpx::util::end(c)));
        HPX_TEST(false);
    }
    catch (std::bad_alloc const&)
    {
        caught_bad_alloc = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_bad_alloc);
}

template <typename ExPolicy, typename IteratorTag>
void test_make_heap_bad_alloc_async(ExPolicy&& p, IteratorTag)
{
    typedef std::vector<std::size_t>::iterator base_iterator;
    typedef test::decorated_iterator<base_iterator, IteratorTag>
        decorated_iterator;

    std::vector<std::size_t> c(10007);
    std::iota(hpx::util::begin(c), hpx::util::end(c), gen());

    bool caught_bad_alloc = false;
    bool returned_from_algorithm = false;
    try
    {
        hpx::future<void> f = hpx::ranges::make_heap(p,
            decorated_iterator(
                hpx::util::begin(c), []() { throw std::bad_alloc(); }),
            decorated_iterator(hpx::util::end(c)));
        returned_from_algorithm = true;
        f.get();

        HPX_TEST(false);
    }
    catch (std::bad_alloc const&)
    {
        caught_bad_alloc = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_bad_alloc);
    HPX_TEST(returned_from_algorithm);
}

template <typename IteratorTag>
void test_make_heap_bad_alloc()
{
    using namespace hpx::execution;

    test_make_heap_bad_alloc(IteratorTag());

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_make_heap_bad_alloc(seq, IteratorTag());
    test_make_heap_bad_alloc(par, IteratorTag());

    test_make_heap_bad_alloc_async(seq(task), IteratorTag());
    test_make_heap_bad_alloc_async(par(task), IteratorTag());
}

void make_heap_bad_alloc_test()
{
    test_make_heap_bad_alloc<std::random_access_iterator_tag>();
}

struct make_heap_proj_item
{
    int key;
    // Deliberately no operator< to verify transparent default comparator
};

struct make_heap_defaulted_greater
{
    bool operator()(int a, int b = 0) const
    {
        return a > b;
    }
};

void make_heap_projection_and_rvalue_test()
{
    std::vector<make_heap_proj_item> const base = {
        {3}, {1}, {4}, {1}, {5}, {9}, {2}, {6}};

    // 1. Value-type-changing projection with default transparent comparator
    {
        auto v = base;
        auto it = hpx::ranges::make_heap(v, &make_heap_proj_item::key);
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, {}, &make_heap_proj_item::key));
    }
    {
        auto v = base;
        auto it = hpx::ranges::make_heap(
            hpx::execution::seq, v, &make_heap_proj_item::key);
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, {}, &make_heap_proj_item::key));
    }
    {
        auto v = base;
        auto it = hpx::ranges::make_heap(
            hpx::execution::par, v, &make_heap_proj_item::key);
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, {}, &make_heap_proj_item::key));
    }
    {
        auto v = base;
        auto it =
            hpx::ranges::make_heap(hpx::execution::par(hpx::execution::task), v,
                &make_heap_proj_item::key)
                .get();
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, {}, &make_heap_proj_item::key));
    }
    // Iterator/sentinel overload with default comparator + projection
    {
        auto v = base;
        auto it = hpx::ranges::make_heap(
            hpx::execution::par, v.begin(), v.end(), &make_heap_proj_item::key);
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, {}, &make_heap_proj_item::key));
    }

    // 2. Borrowed rvalue range (std::span) with custom comparator
    std::vector<int> const nums_base = {3, 1, 4, 1, 5, 9, 2, 6};
    {
        auto v = nums_base;
        auto it = hpx::ranges::make_heap(std::span(v), std::greater<>{});
        HPX_TEST(std::to_address(it) == v.data() + v.size());
        HPX_TEST(std::ranges::is_heap(v, std::greater<>{}));
    }
    {
        auto v = nums_base;
        auto it = hpx::ranges::make_heap(
            hpx::execution::par, std::span(v), std::greater<>{});
        HPX_TEST(std::to_address(it) == v.data() + v.size());
        HPX_TEST(std::ranges::is_heap(v, std::greater<>{}));
    }
    {
        auto v = nums_base;
        auto it =
            hpx::ranges::make_heap(hpx::execution::par(hpx::execution::task),
                std::span(v), std::greater<>{})
                .get();
        HPX_TEST(std::to_address(it) == v.data() + v.size());
        HPX_TEST(std::ranges::is_heap(v, std::greater<>{}));
    }

    // 3. Reject non-borrowed owning temporaries (prevents dangling iterators
    //    and async use-after-free)
    using par_task_t = decltype(hpx::execution::par(hpx::execution::task));
    static_assert(
        !std::invocable<decltype(hpx::ranges::make_heap), std::vector<int>>);
    static_assert(!std::invocable<decltype(hpx::ranges::make_heap),
                  std::vector<int>, std::greater<>>);
    static_assert(!std::invocable<decltype(hpx::ranges::make_heap), par_task_t,
                  std::vector<int>>);
    static_assert(!std::invocable<decltype(hpx::ranges::make_heap), par_task_t,
                  std::vector<int>, std::greater<>>);

    // 4. Disambiguate a comparator that is also unary-callable (defaulted 2nd
    //    argument) from the projection-only overloads
    {
        auto v = nums_base;
        auto it = hpx::ranges::make_heap(v, make_heap_defaulted_greater{});
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, std::greater<>{}));
    }
    {
        auto v = nums_base;
        auto it = hpx::ranges::make_heap(
            hpx::execution::par, v, make_heap_defaulted_greater{});
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, std::greater<>{}));
    }
    {
        auto v = nums_base;
        auto it = hpx::ranges::make_heap(
            v.begin(), v.end(), make_heap_defaulted_greater{});
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, std::greater<>{}));
    }
    {
        auto v = nums_base;
        auto it = hpx::ranges::make_heap(hpx::execution::par, v.begin(),
            v.end(), make_heap_defaulted_greater{});
        HPX_TEST(it == v.end());
        HPX_TEST(std::ranges::is_heap(v, std::greater<>{}));
    }
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    make_heap_test1();
    make_heap_sentinel_test();
    make_heap_sentinel_exception_test();
    make_heap_test2();
    make_heap_exception_test();
    make_heap_bad_alloc_test();
    make_heap_projection_and_rvalue_test();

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

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with a non-zero status");

    return hpx::util::report_errors();
}
