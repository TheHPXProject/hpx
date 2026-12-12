//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <ranges>
#include <stdexcept>
#include <vector>

using hpx::execution::experimental::dependency_graph;
using hpx::execution::experimental::level_order;
using size_type = dependency_graph::size_type;

template <typename Range>
std::vector<size_type> to_vector(Range&& r)
{
    std::vector<size_type> v;
    for (size_type const x : r)
    {
        v.push_back(x);
    }
    return v;
}

void test_empty()
{
    dependency_graph g;
    HPX_TEST(!g.finished());
    g.finish();
    HPX_TEST(g.finished());
    HPX_TEST_EQ(g.nodes(), size_type(0));
    HPX_TEST_EQ(g.jobs(), size_type(0));
    HPX_TEST_EQ(g.levels(), size_type(0));
    HPX_TEST(g.roots().empty());
    HPX_TEST_EQ(g.root_jobs(), size_type(0));
    HPX_TEST_EQ(level_order(g).levels(), size_type(0));
}

// 0 (2 jobs) and 1 (1 job) wait for nothing, 2 (3 jobs) waits for 0 and 1,
// 3 (1 job) waits for 0, 4 (2 jobs) waits for 2 and 3.
void test_small()
{
    dependency_graph g;
    g.reserve(5, 5);
    HPX_TEST_EQ(g.add_node(2, {}), size_type(0));
    HPX_TEST_EQ(g.add_node(1, {}), size_type(1));
    HPX_TEST_EQ(g.add_node(3, {0, 1}), size_type(2));
    std::vector<std::size_t> const before_3{0};
    HPX_TEST_EQ(g.add_node(1, before_3), size_type(3));
    HPX_TEST_EQ(g.add_node(2, {2, 3}), size_type(4));
    // (the levels are known while the graph is built)
    HPX_TEST_EQ(g.levels(), size_type(3));
    g.finish();

    HPX_TEST_EQ(g.nodes(), size_type(5));
    HPX_TEST_EQ(g.jobs(), size_type(9));

    std::vector<size_type> const first{0, 2, 3, 6, 7};
    std::vector<size_type> const last{2, 3, 6, 7, 9};
    for (size_type t = 0; t != 5; ++t)
    {
        HPX_TEST_EQ(g.first_job(t), first[t]);
        HPX_TEST_EQ(g.last_job(t), last[t]);
        for (size_type j = first[t]; j != last[t]; ++j)
        {
            HPX_TEST_EQ(g.node_of(j), t);
        }
    }

    HPX_TEST(to_vector(g.predecessors(0)).empty());
    HPX_TEST(to_vector(g.predecessors(2)) == (std::vector<size_type>{0, 1}));
    HPX_TEST(to_vector(g.predecessors(4)) == (std::vector<size_type>{2, 3}));

    HPX_TEST(to_vector(g.successors(0)) == (std::vector<size_type>{2, 3}));
    HPX_TEST(to_vector(g.successors(1)) == (std::vector<size_type>{2}));
    HPX_TEST(to_vector(g.successors(2)) == (std::vector<size_type>{4}));
    HPX_TEST(to_vector(g.successors(3)) == (std::vector<size_type>{4}));
    HPX_TEST(to_vector(g.successors(4)).empty());

    HPX_TEST(to_vector(g.roots()) == (std::vector<size_type>{0, 1}));
    HPX_TEST_EQ(g.root_jobs(), size_type(3));

    std::vector<size_type> const levels{0, 0, 1, 1, 2};
    for (size_type t = 0; t != 5; ++t)
    {
        HPX_TEST_EQ(g.level(t), levels[t]);
    }
    HPX_TEST_EQ(g.levels(), size_type(3));
    level_order const order(g);
    HPX_TEST_EQ(order.levels(), size_type(3));
    HPX_TEST(
        to_vector(order.jobs_of_level(0)) == (std::vector<size_type>{0, 1, 2}));
    HPX_TEST(to_vector(order.jobs_of_level(1)) ==
        (std::vector<size_type>{3, 4, 5, 6}));
    HPX_TEST(
        to_vector(order.jobs_of_level(2)) == (std::vector<size_type>{7, 8}));
}

// The predecessors can be any input range: one that can't be iterated as
// const, the predecessors of a node of the same graph (while the graph's
// storage grows), and a range that throws, which leaves the graph unchanged.
void test_predecessor_ranges()
{
    dependency_graph g;
    g.add_node(1, {});
    g.add_node(1, {});

    // a filter_view can't be iterated as const
    std::vector<int> const candidates{0, 1, 7};
    auto existing =
        candidates | std::views::filter([](int const t) { return t < 2; });
    HPX_TEST_EQ(g.add_node(1, existing), size_type(2));

    // the predecessors of node 2, read from the graph's own storage, while
    // it grows (no reserve)
    for (size_type t = 3; t != 103; ++t)
    {
        HPX_TEST_EQ(g.add_node(1, g.predecessors(2)), t);
    }

    // a range that throws after its first predecessor
    std::vector<int> const throwing_source{0, 1};
    auto throwing =
        throwing_source | std::views::transform([](int const t) -> int {
            if (t == 1)
            {
                throw std::runtime_error("predecessor");
            }
            return t;
        });
    bool caught = false;
    try
    {
        g.add_node(1, throwing);
    }
    catch (std::runtime_error const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    HPX_TEST_EQ(g.nodes(), size_type(103));
    HPX_TEST_EQ(g.add_node(1, {}), size_type(103));
    HPX_TEST(to_vector(g.predecessors(103)).empty());
    HPX_TEST_EQ(g.level(103), size_type(0));
    g.finish();

    for (size_type t = 2; t != 103; ++t)
    {
        HPX_TEST(
            to_vector(g.predecessors(t)) == (std::vector<size_type>{0, 1}));
        HPX_TEST_EQ(g.level(t), size_type(1));
    }
    HPX_TEST_EQ(g.levels(), size_type(2));
    HPX_TEST_EQ(g.root_jobs(), size_type(3));
    HPX_TEST_EQ(to_vector(g.successors(0)).size(), std::size_t(101));
    HPX_TEST(to_vector(g.successors(103)).empty());
}

// Random graphs: the computed parts agree with the nodes as added.
void test_random(unsigned int seed)
{
    std::mt19937 r(seed);
    std::uniform_int_distribution<size_type> job_count(1, 4);
    std::uniform_int_distribution<int> predecessor_count(0, 3);

    size_type const n = 2000;
    dependency_graph g;
    std::vector<std::vector<size_type>> predecessors(n);
    for (size_type t = 0; t != n; ++t)
    {
        if (t != 0)
        {
            std::uniform_int_distribution<size_type> earlier(
                t > 50 ? t - 50 : 0, t - 1);
            for (int k = predecessor_count(r); k != 0; --k)
            {
                size_type const p = earlier(r);
                if (std::find(predecessors[t].begin(), predecessors[t].end(),
                        p) == predecessors[t].end())
                {
                    predecessors[t].push_back(p);
                }
            }
        }
        HPX_TEST_EQ(g.add_node(job_count(r), predecessors[t]), t);
    }
    g.finish();

    // successors are the inverted predecessors, roots have none
    std::size_t edges = 0;
    std::vector<size_type> roots;
    size_type root_jobs = 0;
    for (size_type t = 0; t != n; ++t)
    {
        HPX_TEST(to_vector(g.predecessors(t)) == predecessors[t]);
        edges += predecessors[t].size();
        if (predecessors[t].empty())
        {
            roots.push_back(t);
            root_jobs += g.last_job(t) - g.first_job(t);
        }
        for (size_type const p : predecessors[t])
        {
            auto const s = to_vector(g.successors(p));
            HPX_TEST_EQ(std::count(s.begin(), s.end(), t), 1);
            HPX_TEST_LT(g.level(p), g.level(t));
        }
    }
    std::size_t successor_edges = 0;
    for (size_type t = 0; t != n; ++t)
    {
        successor_edges += g.successors(t).size();
    }
    HPX_TEST_EQ(successor_edges, edges);
    HPX_TEST(to_vector(g.roots()) == roots);
    HPX_TEST_EQ(g.root_jobs(), root_jobs);

    // every job is in the level of its node, once, and the node of each
    // job has the job
    std::vector<int> seen(g.jobs(), 0);
    level_order const order(g);
    HPX_TEST_EQ(order.levels(), g.levels());
    for (size_type l = 0; l != order.levels(); ++l)
    {
        HPX_TEST(!order.jobs_of_level(l).empty());
        for (size_type const j : order.jobs_of_level(l))
        {
            HPX_TEST_EQ(g.level(g.node_of(j)), l);
            HPX_TEST_LTE(g.first_job(g.node_of(j)), j);
            HPX_TEST_LT(j, g.last_job(g.node_of(j)));
            ++seen[j];
        }
    }
    HPX_TEST(std::all_of(
        seen.begin(), seen.end(), [](int count) { return count == 1; }));

    // A run (see job_graph) in a random order of the ready jobs: every job is
    // reported once, the jobs of a node together and only after all jobs of
    // its predecessors have finished.
    auto run = g.start();
    std::vector<size_type> ready;
    std::vector<int> reported(g.jobs(), 0);
    std::vector<bool> finished(g.jobs(), false);
    auto const sink = [&](size_type first, size_type last) {
        HPX_TEST_LT(first, last);
        size_type const node = g.node_of(first);
        HPX_TEST_EQ(g.first_job(node), first);
        HPX_TEST_EQ(g.last_job(node), last);
        for (size_type const p : g.predecessors(node))
        {
            for (size_type j = g.first_job(p); j != g.last_job(p); ++j)
            {
                HPX_TEST(finished[j]);
            }
        }
        for (size_type j = first; j != last; ++j)
        {
            ++reported[j];
            ready.push_back(j);
        }
    };
    run.ready(sink);
    HPX_TEST_EQ(ready.size(), std::size_t(g.root_jobs()));
    while (!ready.empty())
    {
        std::uniform_int_distribution<std::size_t> pick(0, ready.size() - 1);
        std::size_t const i = pick(r);
        size_type const job = ready[i];
        ready[i] = ready.back();
        ready.pop_back();
        finished[job] = true;
        run.finish(job, sink);
    }
    HPX_TEST(std::all_of(reported.begin(), reported.end(),
        [](int count) { return count == 1; }));
}

int main()
{
    test_empty();
    test_small();
    test_predecessor_ranges();
    for (unsigned int seed = 1; seed != 11; ++seed)
    {
        test_random(seed);
    }
    return hpx::util::report_errors();
}
