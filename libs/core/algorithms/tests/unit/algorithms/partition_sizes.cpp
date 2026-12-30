//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// partition and stable_partition hand out blocks and chunks of a size that
// follows from the size of the range and the number of cores: checks the
// results around the sizes where these change, for differently distributed
// elements, and that a small range is partitioned on one core.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <forward_list>
#include <functional>
#include <iterator>
#include <list>
#include <random>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace ex = hpx::execution::experimental;

namespace {

    struct recording_parameters : ex::task_size_chunk_size
    {
        explicit recording_parameters(std::size_t* cores) noexcept
          : cores_(cores)
        {
        }

        template <typename Executor>
        void collect_execution_parameters(Executor&&, std::size_t,
            std::size_t const cores, std::size_t, std::size_t) const noexcept
        {
            *cores_ = cores;
        }

        std::size_t* cores_;
    };
}    // namespace

template <>
struct hpx::execution::experimental::is_executor_parameters<
    recording_parameters> : std::true_type
{
};

namespace {

    // the elements are their positions, those marked true belong to the left
    struct is_marked
    {
        std::vector<char> const* marks;

        bool operator()(std::size_t const i) const
        {
            return (*marks)[i] != 0;
        }
    };

    std::vector<char> make_marks(
        std::size_t const size, int const kind, std::mt19937& gen)
    {
        std::vector<char> marks(size);
        double const ratios[] = {0.0, 0.1, 0.5, 0.9, 1.0};
        if (kind < 5)
        {
            std::bernoulli_distribution dist(ratios[kind]);
            std::generate(marks.begin(), marks.end(),
                [&] { return static_cast<char>(dist(gen)); });
        }
        else
        {
            // partitioned already (5) or the other way round (6)
            auto const mid =
                marks.begin() + static_cast<std::ptrdiff_t>(size / 3);
            std::fill(marks.begin(), mid, static_cast<char>(kind == 5));
            std::fill(mid, marks.end(), static_cast<char>(kind == 6));
        }
        return marks;
    }

    std::vector<std::size_t> positions(std::size_t const size)
    {
        std::vector<std::size_t> v(size);
        std::generate(
            v.begin(), v.end(), [i = std::size_t(0)]() mutable { return i++; });
        return v;
    }

    template <typename Container, typename Policy>
    void test_partition(Policy const& policy, std::vector<char> const& marks)
    {
        auto const all = positions(marks.size());
        is_marked const pred{&marks};
        std::ptrdiff_t const expected =
            std::count_if(all.begin(), all.end(), pred);

        Container c(all.begin(), all.end());
        auto const end = hpx::partition(policy, c.begin(), c.end(), pred);

        HPX_TEST_EQ(std::distance(c.begin(), end), expected);
        HPX_TEST(std::all_of(c.begin(), end, pred));
        HPX_TEST(std::none_of(end, c.end(), pred));

        // no element was lost
        std::vector<std::size_t> sorted(c.begin(), c.end());
        std::sort(sorted.begin(), sorted.end());
        HPX_TEST(sorted == all);
    }

    template <typename Policy>
    void test_stable_partition(
        Policy const& policy, std::vector<char> const& marks)
    {
        auto c = positions(marks.size());
        auto expected = c;
        is_marked const pred{&marks};
        auto const expected_end =
            std::stable_partition(expected.begin(), expected.end(), pred);

        auto const end =
            hpx::stable_partition(policy, c.begin(), c.end(), pred);

        HPX_TEST_EQ(end - c.begin(), expected_end - expected.begin());
        HPX_TEST(c == expected);
    }

    template <bool Stable = true, typename Executor>
    void test_sizes(Executor const& exec, std::mt19937& gen)
    {
        // (blocks have at least 500 elements, there are 48 for each core)
        for (std::size_t const cores : {1, 2, 3, 7})
        {
            auto const policy =
                hpx::execution::par.on(exec).with(ex::num_cores(cores));
            for (std::size_t const size :
                {0, 1, 499, 500, 501, 1001, 2999, 48001, 100003})
            {
                for (int kind = 0; kind != 7; ++kind)
                {
                    auto const marks = make_marks(size, kind, gen);
                    test_partition<std::vector<std::size_t>>(policy, marks);
                    if constexpr (Stable)
                    {
                        test_stable_partition(policy, marks);
                    }
                    if (size < 5000)
                    {
                        test_partition<std::list<std::size_t>>(policy, marks);
                        test_partition<std::forward_list<std::size_t>>(
                            policy, marks);
                    }
                }
            }
        }
    }

    // An exception thrown for one element, whichever core finds it, arrives as
    // an exception_list.
    template <typename Executor>
    void test_exceptions(Executor const& exec)
    {
        constexpr std::size_t size = 100000;
        auto const policy = hpx::execution::par.on(exec).with(ex::num_cores(4));

        for (std::size_t const bad : {std::size_t(0), size / 2 - 1, size - 1})
        {
            auto const pred = [bad](std::size_t const i) {
                if (i == bad)
                    throw std::runtime_error("test");
                return i % 3 == 0;
            };
            auto const expect_exception = [&](auto const& run) {
                auto v = positions(size);
                bool caught = false;
                try
                {
                    run(v);
                }
                catch (hpx::exception_list const& e)
                {
                    caught = true;
                    HPX_TEST_EQ(e.size(), std::size_t(1));
                }
                HPX_TEST(caught);
            };
            expect_exception([&](auto& v) {
                hpx::partition(policy, v.begin(), v.end(), pred);
            });
            expect_exception([&](auto& v) {
                hpx::stable_partition(policy, v.begin(), v.end(), pred);
            });
            expect_exception([&](auto& v) {
                hpx::partition(
                    policy(hpx::execution::task), v.begin(), v.end(), pred)
                    .get();
            });
            expect_exception([&](auto& v) {
                hpx::stable_partition(
                    policy(hpx::execution::task), v.begin(), v.end(), pred)
                    .get();
            });
        }
    }

    // The exceptions of several cores are the elements of one list.
    template <typename Executor>
    void test_several_exceptions(Executor const& exec)
    {
        auto v = positions(100000);
        bool caught = false;
        try
        {
            hpx::stable_partition(
                hpx::execution::par.on(exec).with(ex::num_cores(4)), v.begin(),
                v.end(),
                [](std::size_t) -> bool { throw std::runtime_error("test"); });
        }
        catch (hpx::exception_list const& list)
        {
            caught = true;
            HPX_TEST_LT(std::size_t(1), list.size());
            for (std::exception_ptr const& e : list)
            {
                HPX_TEST_THROW(std::rethrow_exception(e), std::runtime_error);
            }
        }
        HPX_TEST(caught);
    }

    // an iterator that can't be subtracted
    struct throwing_iterator
      : hpx::util::iterator_adaptor<throwing_iterator,
            std::vector<std::size_t>::iterator>
    {
        using base_type = hpx::util::iterator_adaptor<throwing_iterator,
            std::vector<std::size_t>::iterator>;

        throwing_iterator() = default;
        explicit throwing_iterator(std::vector<std::size_t>::iterator const it)
          : base_type(it)
        {
        }

    private:
        friend class hpx::util::iterator_core_access;

        [[noreturn]] std::ptrdiff_t distance_to(throwing_iterator const&) const
        {
            throw std::runtime_error("test");
        }
    };

    // The exception of an iterator is stored in the future.
    template <typename Executor>
    void test_throwing_iterator(Executor const& exec)
    {
        auto v = positions(1000);
        hpx::future<throwing_iterator> f;
        bool caught = false;
        try
        {
            f = hpx::stable_partition(
                hpx::execution::par(hpx::execution::task).on(exec),
                throwing_iterator(v.begin()), throwing_iterator(v.end()),
                [](std::size_t const i) { return i % 3 == 0; });
        }
        catch (...)
        {
            HPX_TEST(false);
            return;
        }

        try
        {
            f.get();
        }
        catch (hpx::exception_list const&)
        {
            caught = true;
        }
        HPX_TEST(caught);
    }

    // a forward iterator that throws after a number of steps
    struct throwing_forward_iterator
      : hpx::util::iterator_adaptor<throwing_forward_iterator,
            std::vector<std::size_t>::iterator, void, std::forward_iterator_tag>
    {
        using base_type = hpx::util::iterator_adaptor<throwing_forward_iterator,
            std::vector<std::size_t>::iterator, void,
            std::forward_iterator_tag>;

        throwing_forward_iterator() = default;
        throwing_forward_iterator(std::vector<std::size_t>::iterator const it,
            std::atomic<int>& steps_left)
          : base_type(it)
          , steps_left_(&steps_left)
        {
        }

    private:
        friend class hpx::util::iterator_core_access;

        void increment()
        {
            if (--*steps_left_ < 0)
            {
                throw std::runtime_error("test");
            }
            ++this->base_reference();
        }

        std::atomic<int>* steps_left_ = nullptr;
    };

    // The sizes are found without going through the elements once more: after
    // the end was found, the first step is one of the algorithm itself, whose
    // exceptions are reported.
    template <typename Executor>
    void test_throwing_steps(Executor const& exec)
    {
        for (int const more : {1, 5, 9})
        {
            auto v = positions(10);
            std::atomic<int> steps_left(10 + more);
            bool caught = false;
            try
            {
                hpx::partition(hpx::execution::par.on(exec),
                    throwing_forward_iterator(v.begin(), steps_left),
                    throwing_forward_iterator(v.end(), steps_left),
                    [](std::size_t) { return true; });
            }
            catch (hpx::exception_list const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
        }
    }

    // A small range stays on one core, a large one doesn't.
    void test_cores()
    {
        std::size_t const available =
            ex::processing_units_count(hpx::execution::parallel_executor());
        auto const pred = hpx::bind_back(std::equal_to<>(), 1.0);

        for (bool const large : {false, true})
        {
            std::size_t cores = 0;
            auto const policy =
                hpx::execution::par.on(hpx::execution::parallel_executor())
                    .with(recording_parameters(&cores));
            std::vector<double> v(large ? 1000000 : 100, 1.0);

            hpx::partition(policy, v.begin(), v.end(), pred);
            HPX_TEST_EQ(cores > 1, large && available > 1);

            cores = 0;
            hpx::stable_partition(policy, v.begin(), v.end(), pred);
            HPX_TEST_EQ(cores > 1, large && available > 1);
        }
    }

    // Loops over forward iterators are not vectorized: an unsequenced policy
    // uses as many cores as the parallel one.
    void test_unsequenced_cores()
    {
        auto const cores_of = [](auto const& base, std::size_t const size) {
            std::size_t cores = 0;
            std::forward_list<double> l(size, 1.0);
            hpx::partition(base.on(hpx::execution::parallel_executor())
                               .with(recording_parameters(&cores)),
                l.begin(), l.end(),
                hpx::threads::nano_task([](double const d) { return d > 0; }));
            return cores;
        };
        for (std::size_t size = 1000; size < 300000; size *= 2)
        {
            HPX_TEST_EQ(cores_of(hpx::execution::par, size),
                cores_of(hpx::execution::par_unseq, size));
        }
    }
}    // namespace

int hpx_main()
{
    std::mt19937 gen(42);

    test_sizes(hpx::execution::parallel_executor(), gen);
    test_sizes(ex::shared_suspending_fork_join_executor(), gen);
    {
        // (stable_partition needs an executor that runs single tasks)
        ex::fork_join_executor exec;
        test_sizes<false>(exec, gen);
    }

    test_exceptions(hpx::execution::parallel_executor());
    test_exceptions(ex::shared_suspending_fork_join_executor());

    test_several_exceptions(hpx::execution::parallel_executor());
    test_several_exceptions(ex::shared_suspending_fork_join_executor());

    test_throwing_steps(hpx::execution::parallel_executor());
    test_throwing_steps(ex::shared_suspending_fork_join_executor());
    test_throwing_iterator(hpx::execution::parallel_executor());
    test_throwing_iterator(ex::shared_suspending_fork_join_executor());

    test_cores();
    test_unsequenced_cores();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
