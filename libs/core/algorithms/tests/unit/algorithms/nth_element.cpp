//  Copyright (c) 2014 Grant Mercer
//  Copyright (c) 2020 Francisco Jose Tapia (fjtapia@gmail.com )
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <ranges>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include "test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

#define TEST_SIZE 10007

template <typename IteratorTag>
void test_nth_element(IteratorTag)
{
    using base_iterator = std::vector<std::size_t>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });
    std::vector<std::size_t> d = c;

    auto rand_index = std::rand() % TEST_SIZE;

    hpx::nth_element(iterator(std::begin(c)),
        iterator(std::begin(c) + rand_index), iterator(std::end(c)));

    std::nth_element(std::begin(d), std::begin(d) + rand_index, std::end(d));

    HPX_TEST(*(std::begin(c) + rand_index) == *(std::begin(d) + rand_index));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (int k = rand_index + 1; k < TEST_SIZE; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_nth_element(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    using base_iterator = std::vector<std::size_t>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });
    std::vector<std::size_t> d = c;

    auto rand_index = std::rand() % TEST_SIZE;

    hpx::nth_element(policy, iterator(std::begin(c)),
        iterator(std::begin(c) + rand_index), iterator(std::end(c)));

    std::nth_element(std::begin(d), std::begin(d) + rand_index, std::end(d));

    HPX_TEST(*(std::begin(c) + rand_index) == *(std::begin(d) + rand_index));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (int k = rand_index + 1; k < TEST_SIZE; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_nth_element_async(ExPolicy p, IteratorTag)
{
    using base_iterator = std::vector<std::size_t>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });
    std::vector<std::size_t> d = c;

    auto rand_index = std::rand() % TEST_SIZE;

    auto actual = hpx::nth_element(p, iterator(std::begin(c)),
        iterator(std::begin(c) + rand_index), iterator(std::end(c)));

    std::nth_element(std::begin(d), std::begin(d) + rand_index, std::end(d));

    actual.wait();
    HPX_TEST(*(std::begin(c) + rand_index) == *(std::begin(d) + rand_index));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (int k = rand_index + 1; k < TEST_SIZE; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename IteratorTag>
void test_nth_element()
{
    using namespace hpx::execution;
    test_nth_element(IteratorTag());
    test_nth_element(seq, IteratorTag());
    test_nth_element(par, IteratorTag());
    test_nth_element(par_unseq, IteratorTag());

    test_nth_element_async(seq(task), IteratorTag());
    test_nth_element_async(par(task), IteratorTag());
}

void nth_element_test()
{
    test_nth_element<std::random_access_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy, typename IteratorTag>
void test_nth_element_exception(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    using base_iterator = std::vector<std::size_t>::iterator;
    using decorated_iterator =
        test::decorated_iterator<base_iterator, IteratorTag>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });

    auto rand_index = std::rand() % TEST_SIZE;

    bool caught_exception = false;
    try
    {
        hpx::nth_element(policy,
            decorated_iterator(
                std::begin(c), []() { throw std::runtime_error("test"); }),
            decorated_iterator(std::begin(c) + rand_index,
                []() { throw std::runtime_error("test"); }),
            decorated_iterator(
                std::end(c), []() { throw std::runtime_error("test"); }));
        HPX_TEST(false);
    }
    catch (hpx::exception_list const& e)
    {
        caught_exception = true;
        test::test_num_exceptions<ExPolicy, IteratorTag>::call(policy, e);
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

template <typename ExPolicy, typename IteratorTag>
void test_nth_element_async_exception(ExPolicy p, IteratorTag)
{
    using base_iterator = std::vector<std::size_t>::iterator;
    using decorated_iterator =
        test::decorated_iterator<base_iterator, IteratorTag>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });

    auto rand_index = std::rand() % TEST_SIZE;

    bool caught_exception = false;
    bool returned_from_algorithm = false;
    try
    {
        auto f = hpx::nth_element(p,
            decorated_iterator(
                std::begin(c), []() { throw std::runtime_error("test"); }),
            decorated_iterator(std::begin(c) + rand_index,
                []() { throw std::runtime_error("test"); }),
            decorated_iterator(
                std::end(c), []() { throw std::runtime_error("test"); }));
        returned_from_algorithm = true;
        f.get();

        HPX_TEST(false);
    }
    catch (hpx::exception_list const& e)
    {
        caught_exception = true;
        test::test_num_exceptions<ExPolicy, IteratorTag>::call(p, e);
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
    HPX_TEST(returned_from_algorithm);
}

template <typename IteratorTag>
void test_nth_element_exception()
{
    using namespace hpx::execution;
    //If the execution policy object is of type vector_execution_policy,
    //  std::terminate shall be called. therefore we do not test exceptions
    //  with a vector execution policy
    test_nth_element_exception(seq, IteratorTag());
    test_nth_element_exception(par, IteratorTag());

    test_nth_element_async_exception(seq(task), IteratorTag());
    test_nth_element_async_exception(par(task), IteratorTag());
}

void nth_element_exception_test()
{
    test_nth_element_exception<std::random_access_iterator_tag>();
}

//////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy, typename IteratorTag>
void test_nth_element_bad_alloc(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    using base_iterator = std::vector<std::size_t>::iterator;
    using decorated_iterator =
        test::decorated_iterator<base_iterator, IteratorTag>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });

    auto rand_index = std::rand() % TEST_SIZE;

    bool caught_bad_alloc = false;
    try
    {
        hpx::nth_element(policy,
            decorated_iterator(std::begin(c), []() { throw std::bad_alloc(); }),
            decorated_iterator(
                std::begin(c) + rand_index, []() { throw std::bad_alloc(); }),
            decorated_iterator(std::end(c), []() { throw std::bad_alloc(); }));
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
void test_nth_element_async_bad_alloc(ExPolicy p, IteratorTag)
{
    using base_iterator = std::vector<std::size_t>::iterator;
    using decorated_iterator =
        test::decorated_iterator<base_iterator, IteratorTag>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });

    auto rand_index = std::rand() % TEST_SIZE;

    bool caught_bad_alloc = false;
    bool returned_from_algorithm = false;
    try
    {
        auto f = hpx::nth_element(p,
            decorated_iterator(std::begin(c), []() { throw std::bad_alloc(); }),
            decorated_iterator(
                std::begin(c) + rand_index, []() { throw std::bad_alloc(); }),
            decorated_iterator(std::end(c), []() { throw std::bad_alloc(); }));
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
void test_nth_element_bad_alloc()
{
    using namespace hpx::execution;

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_nth_element_bad_alloc(par, IteratorTag());
    test_nth_element_bad_alloc(seq, IteratorTag());

    test_nth_element_async_bad_alloc(seq(task), IteratorTag());
    test_nth_element_async_bad_alloc(par(task), IteratorTag());
}

void nth_element_bad_alloc_test()
{
    test_nth_element_bad_alloc<std::random_access_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
// Small ranges, where the partitioning narrows down to a range of one
// element. The range is followed by a guard element with the same key as the
// largest element of the range: nth_element must neither compare it nor move
// it (an element with an equal key is the one that would be swapped in).
struct keyed_value
{
    int key;
    int id;
};

constexpr int guard_id = -1;

template <typename NthElement>
void test_nth_element_small_range(char const* name,
    std::vector<int> const& keys, std::size_t const nth_index,
    NthElement&& nth_element)
{
    std::vector<keyed_value> buf;
    for (std::size_t i = 0; i != keys.size(); ++i)
    {
        buf.push_back({keys[i], static_cast<int>(i)});
    }
    int const guard_key = *std::max_element(keys.begin(), keys.end());
    buf.push_back({guard_key, guard_id});

    std::atomic<int> guard_compared(0);
    auto comp = [&](keyed_value const& a, keyed_value const& b) {
        if (a.id == guard_id || b.id == guard_id)
        {
            ++guard_compared;
        }
        return a.key < b.key;
    };

    auto const first = buf.begin();
    auto const last = buf.begin() + static_cast<std::ptrdiff_t>(keys.size());
    auto const nth = first + static_cast<std::ptrdiff_t>(nth_index);
    nth_element(first, nth, last, comp);

    // the guard is neither compared, nor moved into the range
    HPX_TEST_EQ_MSG(guard_compared.load(), 0, name);
    HPX_TEST_EQ_MSG(last->id, guard_id, name);
    HPX_TEST_EQ_MSG(last->key, guard_key, name);
    for (auto it = first; it != last; ++it)
    {
        HPX_TEST_NEQ_MSG(it->id, guard_id, name);
    }

    // the nth element is the one std::nth_element finds, and the range is
    // partitioned around it
    std::vector<int> expected(keys);
    std::nth_element(expected.begin(),
        expected.begin() + static_cast<std::ptrdiff_t>(nth_index),
        expected.end());
    HPX_TEST_EQ_MSG(nth->key, expected[nth_index], name);
    for (auto it = first; it != nth; ++it)
    {
        HPX_TEST_LTE_MSG(it->key, nth->key, name);
    }
    for (auto it = nth + 1; it != last; ++it)
    {
        HPX_TEST_LTE_MSG(nth->key, it->key, name);
    }
}

template <typename NthElement>
void test_nth_element_small_ranges(NthElement&& nth_element)
{
    std::vector<int> ascending(100);
    std::iota(ascending.begin(), ascending.end(), 0);

    test_nth_element_small_range("one element", {42}, 0, nth_element);
    test_nth_element_small_range(
        "two elements, nth = first", {2, 1}, 0, nth_element);
    test_nth_element_small_range(
        "two elements, nth = last - 1", {2, 1}, 1, nth_element);
    test_nth_element_small_range(
        "sorted three elements, nth = last - 1", {1, 2, 3}, 2, nth_element);
    test_nth_element_small_range("sorted range, nth = last - 1", ascending,
        ascending.size() - 1, nth_element);
}

void nth_element_small_range_test()
{
    using namespace hpx::execution;

    test_nth_element_small_ranges(
        [](auto first, auto nth, auto last, auto comp) {
            hpx::nth_element(seq, first, nth, last, comp);
        });
    test_nth_element_small_ranges(
        [](auto first, auto nth, auto last, auto comp) {
            hpx::nth_element(par, first, nth, last, comp);
        });
    test_nth_element_small_ranges(
        [](auto first, auto nth, auto last, auto comp) {
            hpx::nth_element(par(task), first, nth, last, comp).get();
        });
    test_nth_element_small_ranges(
        [](auto first, auto nth, auto last, auto comp) {
            hpx::ranges::nth_element(par, first, nth, last, comp);
        });
    test_nth_element_small_ranges(
        [](auto first, auto nth, auto last, auto comp) {
            hpx::ranges::nth_element(
                par, std::ranges::subrange(first, last), nth, comp);
        });
}

////////////////////////////////////////////////////////////////////////////
// With par(task), the partitioning runs on the policy's executor: the future
// is returned before it is done. The comparator waits until the future was
// returned, so a partitioning that ran on the calling thread would wait for
// the deadline and fail the test instead of hanging.
template <typename Call>
void test_nth_element_task_returns_early(Call call)
{
    std::vector<std::size_t> c(TEST_SIZE);
    std::iota(std::begin(c), std::end(c), std::size_t(0));
    std::shuffle(std::begin(c), std::end(c), gen);

    std::atomic<bool> returned(false);
    std::atomic<bool> timed_out(false);
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    auto comp = [&](std::size_t a, std::size_t b) {
        while (!returned.load(std::memory_order_acquire))
        {
            if (std::chrono::steady_clock::now() > deadline)
            {
                timed_out = true;
                break;
            }
            hpx::this_thread::yield();
        }
        return a < b;
    };

    std::size_t const nth = TEST_SIZE / 3;
    auto f = call(std::begin(c),
        std::begin(c) + static_cast<std::ptrdiff_t>(nth), std::end(c), comp);
    returned.store(true, std::memory_order_release);
    f.get();

    HPX_TEST(!timed_out.load());
    HPX_TEST_EQ(c[nth], nth);
}

void nth_element_task_returns_early_test()
{
    using namespace hpx::execution;
    test_nth_element_task_returns_early(
        [](auto first, auto nth, auto last, auto comp) {
            return hpx::nth_element(par(task), first, nth, last, comp);
        });
}

////////////////////////////////////////////////////////////////////////////
// With par(task), errors while setting up the task go into the returned
// future, as errors of the partitioning do. Copying the policy for the task
// copies its executor parameters; once armed, the copy constructor of these
// parameters throws (once).
std::atomic<bool> throw_on_copy_armed(false);

struct throw_on_copy_parameters
{
    throw_on_copy_parameters() = default;

    throw_on_copy_parameters(throw_on_copy_parameters const&)
    {
        if (throw_on_copy_armed.exchange(false))
        {
            throw std::runtime_error("throw_on_copy_parameters");
        }
    }

    throw_on_copy_parameters(throw_on_copy_parameters&&) = default;
    throw_on_copy_parameters& operator=(
        throw_on_copy_parameters const&) = default;
    throw_on_copy_parameters& operator=(throw_on_copy_parameters&&) = default;
};

template <>
struct hpx::execution::experimental::is_executor_parameters<
    throw_on_copy_parameters> : std::true_type
{
};

void nth_element_task_setup_exception_test()
{
    using namespace hpx::execution;

    std::vector<std::size_t> c(TEST_SIZE);
    std::iota(std::begin(c), std::end(c), std::size_t(0));
    std::shuffle(std::begin(c), std::end(c), gen);

    auto policy = par(task).with(throw_on_copy_parameters());
    std::size_t const nth = TEST_SIZE / 3;

    throw_on_copy_armed = true;
    bool caught_on_call = false;
    bool caught_on_get = false;
    try
    {
        auto f = hpx::nth_element(policy, std::begin(c),
            std::begin(c) + static_cast<std::ptrdiff_t>(nth), std::end(c));
        try
        {
            f.get();
        }
        catch (hpx::exception_list const& e)
        {
            caught_on_get = true;
            HPX_TEST_EQ(e.size(), std::size_t(1));
        }
        catch (...)
        {
            HPX_TEST(false);
        }
    }
    catch (...)
    {
        caught_on_call = true;
    }
    throw_on_copy_armed = false;

    HPX_TEST(!caught_on_call);
    HPX_TEST(caught_on_get);
}

////////////////////////////////////////////////////////////////////////////
// Elements that can be moved but not copied: par and par(task) partition
// around the pivot in place (see detail::pivot_element), the first element
// included. The move constructor is user-provided, so that the type isn't
// trivially copyable (detail::pivot_element copies those).
struct move_only
{
    explicit move_only(std::size_t v) noexcept
      : value(v)
    {
    }

    move_only(move_only const&) = delete;
    move_only(move_only&& other) noexcept
      : value(other.value)
    {
    }
    move_only& operator=(move_only const&) = delete;
    move_only& operator=(move_only&&) = default;

    friend bool operator<(move_only const& lhs, move_only const& rhs) noexcept
    {
        return lhs.value < rhs.value;
    }

    std::size_t value;
};

template <typename Call>
void test_nth_element_move_only(Call call)
{
    std::size_t const size = TEST_SIZE;
    for (std::size_t const nth : {std::size_t(0), size / 3, size - 1})
    {
        std::vector<std::size_t> order(size);
        std::iota(std::begin(order), std::end(order), std::size_t(0));
        std::shuffle(std::begin(order), std::end(order), gen);

        std::vector<move_only> c;
        c.reserve(size);
        for (std::size_t const v : order)
        {
            c.emplace_back(v);
        }

        auto const pos = std::begin(c) + static_cast<std::ptrdiff_t>(nth);
        call(std::begin(c), pos, std::end(c));

        HPX_TEST_EQ(pos->value, nth);
        HPX_TEST(std::none_of(
            std::begin(c), pos, [&](move_only const& v) { return *pos < v; }));
        HPX_TEST(std::none_of(
            pos, std::end(c), [&](move_only const& v) { return v < *pos; }));
    }
}

void nth_element_move_only_test()
{
    using namespace hpx::execution;
    test_nth_element_move_only([](auto first, auto nth, auto last) {
        hpx::nth_element(par, first, nth, last);
    });
    test_nth_element_move_only([](auto first, auto nth, auto last) {
        hpx::nth_element(par(task), first, nth, last).get();
    });
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    nth_element_test();
    nth_element_small_range_test();
    nth_element_task_returns_early_test();
    nth_element_task_setup_exception_test();
    nth_element_move_only_test();
    nth_element_exception_test();
    nth_element_bad_alloc_test();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
