//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The table of the cores a loop gets by its work: the table learned from
// given times, its text as the runtime reads it, the lines of a child, and a
// short sweep on the running pool.

#include <hpx/init.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tuning.hpp>

#include <cmath>
#include <cstddef>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace tuning = hpx::tuning;

namespace {

    // the times of one case on the given core counts: the best at best,
    // each doubling away from it 50 percent slower
    void add_case(std::vector<tuning::table_shape_time>& times,
        std::string const& executor, std::size_t const pool_size,
        std::size_t const elements, double const work_us,
        std::size_t const best, std::vector<std::size_t> const& core_counts)
    {
        for (char const* placement : {"warm", "cold"})
        {
            for (std::size_t const cores : core_counts)
            {
                double const distance = std::abs(std::log2(
                    static_cast<double>(cores) / static_cast<double>(best)));
                times.push_back(tuning::table_shape_time{executor, pool_size,
                    "copy", elements, placement, work_us, cores,
                    10.0 * (1.0 + 0.5 * distance)});
            }
        }
    }

    void test_learn()
    {
        std::vector<std::size_t> const counts = {1, 2, 4, 8};

        // the best cores grow with the work: a breakpoint between the works
        // at each change
        {
            std::vector<tuning::table_shape_time> times;
            std::map<double, std::size_t> const best = {
                {1.0, 1}, {2.0, 1}, {4.0, 2}, {8.0, 2}, {16.0, 4}, {32.0, 8}};
            std::size_t elements = 1000;
            for (auto const& [work, cores] : best)
                add_case(times, "parallel", 8, elements++, work, cores, counts);
            // another executor's times are left out
            add_case(times, "suspending_fork_join", 8, 1, 1.0, 8, counts);

            auto const table = tuning::learn_cores_by_work(times);
            HPX_TEST_EQ(table.size(), std::size_t(3));
            if (table.size() == 3)
            {
                // in whole picoseconds
                HPX_TEST_EQ(table[0].work_us, 2.828427);
                HPX_TEST_EQ(table[0].cores, std::size_t(2));
                HPX_TEST_EQ(table[1].work_us, 11.313708);
                HPX_TEST_EQ(table[1].cores, std::size_t(4));
                HPX_TEST_EQ(table[2].work_us, 22.627417);
                HPX_TEST_EQ(table[2].cores, std::size_t(8));
            }
        }

        // more work never gets fewer cores, even where a case is best on
        // fewer
        {
            std::vector<tuning::table_shape_time> times;
            add_case(times, "parallel", 8, 1, 1.0, 1, counts);
            add_case(times, "parallel", 8, 2, 2.0, 8, counts);
            add_case(times, "parallel", 8, 3, 4.0, 2, counts);
            add_case(times, "parallel", 8, 4, 8.0, 8, counts);
            auto const table = tuning::learn_cores_by_work(times);
            HPX_TEST(!table.empty());
            for (std::size_t i = 1; i < table.size(); ++i)
            {
                HPX_TEST_LT(table[i - 1].work_us, table[i].work_us);
                HPX_TEST_LT(table[i - 1].cores, table[i].cores);
            }
        }

        // a table that starts above one core starts at half the smallest
        // work
        {
            std::vector<tuning::table_shape_time> times;
            add_case(times, "parallel", 8, 1, 3.0, 4, counts);
            add_case(times, "parallel", 8, 2, 6.0, 4, counts);
            auto const table = tuning::learn_cores_by_work(times);
            HPX_TEST_EQ(table.size(), std::size_t(1));
            if (table.size() == 1)
            {
                HPX_TEST_LT(std::abs(table[0].work_us - 1.5), 1e-9);
                HPX_TEST_EQ(table[0].cores, std::size_t(4));
            }
        }

        // every loop best on one core: no table
        {
            std::vector<tuning::table_shape_time> times;
            add_case(times, "parallel", 8, 1, 1.0, 1, counts);
            add_case(times, "parallel", 8, 2, 2.0, 1, counts);
            HPX_TEST(tuning::learn_cores_by_work(times).empty());
        }
        HPX_TEST(tuning::learn_cores_by_work({}).empty());

        // the loops without a work, in the order they appear
        {
            std::vector<tuning::table_shape_time> times;
            add_case(times, "parallel", 8, 1, 1.0, 1, counts);
            for (char const* loop : {"unique", "copy", "merge", "unique"})
            {
                times.push_back(tuning::table_shape_time{
                    "parallel", 8, loop, 2, "warm", 0.0, 1, 1.0});
            }
            std::vector<std::string> const expected = {
                "unique", "copy", "merge"};
            HPX_TEST(tuning::loops_without_work(times) == expected);
            HPX_TEST(tuning::loops_without_work({}).empty());
        }

        // loops of the same work are one decision, which a table can give:
        // one core for both (1.1 times the best of the second) rather than
        // each its best, which would give the first two cores (100 times)
        {
            std::vector<tuning::table_shape_time> times;
            auto const add = [&](std::size_t elements, std::size_t cores,
                                 double us) {
                times.push_back(tuning::table_shape_time{
                    "parallel", 2, "copy", elements, "warm", 10.0, cores, us});
            };
            add(1, 1, 1.0);
            add(1, 2, 100.0);
            add(2, 1, 1.1);
            add(2, 2, 1.0);
            HPX_TEST(tuning::learn_cores_by_work(times).empty());
        }

        // loops less than a picosecond apart are one decision too: no
        // breakpoint the runtime reads lies between them
        {
            std::vector<tuning::table_shape_time> times;
            auto const add = [&](std::size_t elements, double work_us,
                                 std::size_t cores, double us) {
                times.push_back(tuning::table_shape_time{"parallel", 2, "copy",
                    elements, "warm", work_us, cores, us});
            };
            add(1, 1.0, 1, 1.0);
            add(1, 1.0, 2, 100.0);
            add(2, 1.0000004, 1, 1.1);
            add(2, 1.0000004, 2, 1.0);
            HPX_TEST(tuning::learn_cores_by_work(times).empty());

            // a picosecond apart, they are told apart
            times.clear();
            add(1, 1.0, 1, 1.0);
            add(1, 1.0, 2, 100.0);
            add(2, 1.000001, 1, 1.1);
            add(2, 1.000001, 2, 1.0);
            auto const table = tuning::learn_cores_by_work(times);
            HPX_TEST_EQ(table.size(), std::size_t(1));
            if (table.size() == 1)
            {
                HPX_TEST_EQ(table[0].work_us, 1.000001);
                HPX_TEST_EQ(table[0].cores, std::size_t(2));
                HPX_TEST_EQ(tuning::cores_by_work_text(table),
                    std::string("1.000001:2"));
            }
        }

        // loops above the largest work a table may have are one decision:
        // one core for both (1.1 times the best of the second) rather than
        // two from the largest work on (100 times the best of the first)
        {
            double const max_us =
                hpx::execution::experimental::detail::max_cores_by_work_us;
            std::vector<tuning::table_shape_time> times;
            auto const add = [&](std::size_t elements, double work_us,
                                 std::size_t cores, double us) {
                times.push_back(tuning::table_shape_time{"parallel", 2, "copy",
                    elements, "warm", work_us, cores, us});
            };
            add(1, 1.1 * max_us, 1, 1.0);
            add(1, 1.1 * max_us, 2, 100.0);
            add(2, 2.0 * max_us, 1, 1.1);
            add(2, 2.0 * max_us, 2, 1.0);
            HPX_TEST(tuning::learn_cores_by_work(times).empty());
        }

        // a change of the cores above the largest work a table may have
        // takes effect from there instead of being lost
        {
            std::vector<std::size_t> const few = {1, 2, 4};
            std::vector<tuning::table_shape_time> times;
            add_case(times, "parallel", 4, 1, 500000.0, 2, few);
            add_case(times, "parallel", 4, 2, 2500000.0, 4, few);
            auto const table = tuning::learn_cores_by_work(times);
            HPX_TEST_EQ(table.size(), std::size_t(2));
            if (table.size() == 2)
            {
                HPX_TEST_EQ(table[0].work_us, 250000.0);
                HPX_TEST_EQ(table[0].cores, std::size_t(2));
                HPX_TEST_EQ(table[1].work_us,
                    hpx::execution::experimental::detail::max_cores_by_work_us);
                HPX_TEST_EQ(table[1].cores, std::size_t(4));
            }
            HPX_TEST_EQ(
                hpx::execution::experimental::detail::parse_cores_by_work(
                    tuning::cores_by_work_text(table))
                    .size(),
                std::size_t(2));
        }
    }

    void test_text()
    {
        namespace ex = hpx::execution::experimental;

        std::string const text =
            tuning::cores_by_work_text({{std::sqrt(8.0), 2},
                {std::sqrt(128.0), 4}, {std::sqrt(512.0), 8}});
        HPX_TEST_EQ(text, std::string("2.828427:2,11.313708:4,22.627417:8"));

        // the runtime reads it as the same table
        auto const parsed = ex::detail::parse_cores_by_work(text);
        HPX_TEST_EQ(parsed.size(), std::size_t(3));
        if (parsed.size() == 3)
        {
            HPX_TEST_EQ(parsed[0].work_ps, 2828427.0);
            HPX_TEST_EQ(parsed[2].cores, std::size_t(8));
        }

        // without trailing zeros
        HPX_TEST_EQ(tuning::cores_by_work_text({{1.5, 2}, {250000.0, 4}}),
            std::string("1.5:2,250000:4"));

        // breakpoints less than a picosecond apart are merged, the later
        // one's cores kept
        HPX_TEST_EQ(
            tuning::cores_by_work_text({{1.0000001, 2}, {1.0000004, 4}}),
            std::string("1:4"));
        HPX_TEST(tuning::cores_by_work_text({}).empty());
        HPX_TEST(!ex::detail::parse_cores_by_work(
            tuning::cores_by_work_text(
                {{0.5, 2}, {1.0000004, 4}, {1.0000009, 8}}))
                .empty());
    }

    void test_lines_and_runs()
    {
        tuning::table_shape_time const t{"suspending_fork_join", 16, "merge",
            65536, "foreign", 123.25, 4, 45.5};
        auto const back = tuning::table_time_from_line(tuning::to_line(t));
        HPX_TEST(back.has_value());
        if (back)
        {
            HPX_TEST_EQ(back->executor, t.executor);
            HPX_TEST_EQ(back->pool_size, t.pool_size);
            HPX_TEST_EQ(back->loop, t.loop);
            HPX_TEST_EQ(back->elements, t.elements);
            HPX_TEST_EQ(back->placement, t.placement);
            HPX_TEST_EQ(back->work_us, t.work_us);
            HPX_TEST_EQ(back->cores, t.cores);
            HPX_TEST_EQ(back->median_us, t.median_us);
        }
        HPX_TEST(!tuning::table_time_from_line("parallel 16 4 64").has_value());
        HPX_TEST(!tuning::table_time_from_line(tuning::to_line(t) + " 1"));

        // the median of three runs, shape by shape
        std::vector<tuning::table_shape_time> runs;
        for (double const us : {30.0, 10.0, 20.0})
        {
            tuning::table_shape_time r = t;
            r.median_us = us;
            r.work_us = us / 10.0;
            runs.push_back(r);
            r.cores = 8;
            runs.push_back(r);
        }
        auto const medians = tuning::median_of_table_runs(runs);
        HPX_TEST_EQ(medians.size(), std::size_t(2));
        if (medians.size() == 2)
        {
            HPX_TEST_EQ(medians[0].cores, std::size_t(4));
            HPX_TEST_EQ(medians[0].median_us, 20.0);
            HPX_TEST_EQ(medians[0].work_us, 2.0);
            HPX_TEST_EQ(medians[1].cores, std::size_t(8));
        }
    }

    void test_settings()
    {
        std::vector<std::size_t> const counts = {1, 2, 4};
        std::vector<tuning::table_shape_time> times;
        add_case(times, "parallel", 4, 1, 1.0, 1, counts);
        add_case(times, "parallel", 4, 2, 10.0, 4, counts);
        // one core for everything: no setting
        add_case(times, "suspending_fork_join", 4, 1, 1.0, 1, counts);

        std::vector<tuning::ini_section> sections{
            {"hpx.task_size_chunk_size.parallel.4",
                {{"hpx.task_size_chunk_size.parallel.4.start_cost_ns", "1000",
                    "", false}}}};
        tuning::add_cores_by_work_settings(sections, times);
        HPX_TEST_EQ(sections.size(), std::size_t(1));
        HPX_TEST_EQ(sections[0].settings.size(), std::size_t(2));
        if (sections[0].settings.size() == 2)
        {
            HPX_TEST_EQ(sections[0].settings[1].key,
                std::string(
                    "hpx.task_size_chunk_size.parallel.4.cores_by_work_us"));
            HPX_TEST_EQ(
                sections[0].settings[1].value, std::string("3.162278:4"));
        }

        // a section that doesn't exist yet is created
        std::vector<tuning::ini_section> none;
        tuning::add_cores_by_work_settings(none, times);
        HPX_TEST_EQ(none.size(), std::size_t(1));
        if (none.size() == 1)
        {
            HPX_TEST_EQ(none[0].name,
                std::string("hpx.task_size_chunk_size.parallel.4"));
        }
    }

    int hpx_main()
    {
        // a short sweep on the running pool: every executor, loop,
        // placement and core count once, with a work and a time
        tuning::chunk_table_options options;
        options.loops = {"copy", "merge"};
        options.sizes = {4096};
        options.repeats = 1;
        options.evict_bytes = std::size_t(1) << 20;
        auto const times = tuning::measure_table_times(options);

        std::size_t const workers = hpx::get_num_worker_threads();
        std::set<std::size_t> counts;
        for (std::size_t c = 1; c < workers; c *= 2)
            counts.insert(c);
        counts.insert(workers);
        HPX_TEST_EQ(times.size(),
            tuning::chunk_table_executors().size() * options.loops.size() *
                options.placements.size() * counts.size());
        for (tuning::table_shape_time const& t : times)
        {
            HPX_TEST_EQ(t.pool_size, workers);
            HPX_TEST(counts.count(t.cores) == 1);
            HPX_TEST_LT(0.0, t.work_us);
            HPX_TEST_LT(0.0, t.median_us);
        }

        options.loops = {"no_such_loop"};
        HPX_TEST_THROW(
            tuning::measure_table_times(options), std::invalid_argument);
        options.loops = {"copy"};
        options.placements = {"lukewarm"};
        HPX_TEST_THROW(
            tuning::measure_table_times(options), std::invalid_argument);
        // a loop needs at least two elements
        options.placements = {"warm"};
        for (std::size_t const size : {0, 1})
        {
            options.sizes = {size};
            HPX_TEST_THROW(
                tuning::measure_table_times(options), std::invalid_argument);
        }

        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    test_learn();
    test_text();
    test_lines_and_runs();
    test_settings();

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
