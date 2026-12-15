//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The slots of a region of the suspending fork-join executor that holds the
// calling thread's slot (detail::slot_domains::region_start): the region
// holds the caller's slot, doesn't wrap around, and spans the fewest
// domains, level by level from the coarsest. Checked against every start on
// made-up domains of the slots, also where the slot order comes back to a
// domain, and on the examples of the review of #8540.

#include <hpx/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ex = hpx::execution::experimental;

namespace {

    using levels_type = std::vector<std::vector<std::size_t>>;

    // the levels slot_domains keeps: more than one domain, fewer than the
    // slots, coarsest first
    levels_type kept_levels(levels_type const& levels, std::size_t const n)
    {
        std::vector<std::pair<std::size_t, std::vector<std::size_t>>> kept;
        for (auto const& ids : levels)
        {
            std::size_t const domains =
                std::set<std::size_t>(ids.begin(), ids.end()).size();
            if (domains > 1 && domains < n)
                kept.emplace_back(domains, ids);
        }
        std::stable_sort(kept.begin(), kept.end(),
            [](auto const& a, auto const& b) { return a.first < b.first; });
        levels_type result;
        for (auto& k : kept)
            result.push_back(std::move(k.second));
        return result;
    }

    // the domains the count slots from start span, per kept level
    std::vector<std::size_t> spans(levels_type const& kept,
        std::size_t const start, std::size_t const count)
    {
        std::vector<std::size_t> result;
        for (auto const& ids : kept)
        {
            result.push_back(std::set<std::size_t>(
                ids.begin() + static_cast<std::ptrdiff_t>(start),
                ids.begin() + static_cast<std::ptrdiff_t>(start + count))
                    .size());
        }
        return result;
    }

    // region_start against every start whose region holds the caller's
    // slot and doesn't wrap: the one it picks spans no more domains than
    // any of them
    void check_layout(
        levels_type const& levels, std::size_t const n, std::string const& name)
    {
        ex::detail::slot_domains d;
        d.init(levels, n);
        levels_type const kept = kept_levels(levels, n);
        HPX_TEST_EQ_MSG(d.num_levels(), kept.size(), name.c_str());

        for (std::size_t count = 1; count < n; ++count)
        {
            for (std::size_t caller = 0; caller != n; ++caller)
            {
                std::size_t const start = d.region_start(caller, count);
                std::string const where = name + ", caller " +
                    std::to_string(caller) + ", count " +
                    std::to_string(count) + ", start " + std::to_string(start);
                HPX_TEST_MSG(start <= caller && caller < start + count &&
                        start + count <= n,
                    where.c_str());
                if (kept.empty())
                    continue;

                std::vector<std::size_t> const chosen =
                    spans(kept, start, count);
                std::size_t const lo =
                    caller + 1 >= count ? caller + 1 - count : 0;
                std::size_t const hi = (std::min) (caller, n - count);
                for (std::size_t s = lo; s <= hi; ++s)
                {
                    HPX_TEST_MSG(!(spans(kept, s, count) < chosen),
                        (where + ": start " + std::to_string(s) +
                            " spans fewer domains")
                            .c_str());
                }
                for (std::size_t l = 0; l != kept.size(); ++l)
                {
                    HPX_TEST_EQ_MSG(
                        d.domains(l, start, count), chosen[l], where.c_str());
                }
            }
        }
    }

    void check_examples()
    {
        // a domain that the slot order comes back to (L3 numbers): caller
        // slot 2, four slots: slots 0 to 3 span two caches, 2 to 5 three
        {
            ex::detail::slot_domains d;
            d.init({{0, 1, 0, 1, 2, 2}}, 6);
            HPX_TEST_EQ(d.region_start(2, 4), std::size_t(0));
            HPX_TEST_EQ(d.domains(0, 0, 4), std::size_t(2));
            HPX_TEST_EQ(d.domains(0, 2, 4), std::size_t(3));
        }
        // caller slot 1, two slots: slots 1 and 2 share a cache, 0 and 1
        // don't
        {
            ex::detail::slot_domains d;
            d.init({{0, 1, 1, 0}}, 4);
            HPX_TEST_EQ(d.region_start(1, 2), std::size_t(1));
        }
        // contiguous domains: two sockets of four slots, caches of two
        {
            ex::detail::slot_domains d;
            d.init({{0, 0, 0, 0, 1, 1, 1, 1}, {0, 0, 1, 1, 2, 2, 3, 3}}, 8);
            HPX_TEST_EQ(d.num_levels(), std::size_t(2));
            HPX_TEST_EQ(d.region_start(3, 2), std::size_t(2));
            HPX_TEST_EQ(d.region_start(5, 4), std::size_t(4));
            HPX_TEST_EQ(d.domains(1, 1, 4), std::size_t(3));
        }
        // two sockets whose PUs alternate in slot order: every region of
        // two slots or more spans both, the first start is taken
        {
            std::vector<std::size_t> sockets(512);
            for (std::size_t s = 0; s != sockets.size(); ++s)
                sockets[s] = s % 2;
            ex::detail::slot_domains d;
            d.init({sockets}, 512);
            HPX_TEST_EQ(d.region_start(255, 256), std::size_t(0));
            HPX_TEST_EQ(d.domains(0, 0, 256), std::size_t(2));
            HPX_TEST_EQ(d.region_start(300, 2), std::size_t(299));
        }
        // the same with contiguous caches of four slots below them, every
        // start checked
        {
            std::vector<std::size_t> sockets(64);
            std::vector<std::size_t> caches(64);
            for (std::size_t s = 0; s != sockets.size(); ++s)
            {
                sockets[s] = s % 2;
                caches[s] = s / 4;
            }
            check_layout({sockets, caches}, 64, "alternating sockets");
        }
        // without levels (one domain, or one per slot): the aligned block
        {
            ex::detail::slot_domains d;
            d.init({{0, 0, 0, 0}, {0, 1, 2, 3}}, 4);
            HPX_TEST_EQ(d.num_levels(), std::size_t(0));
            HPX_TEST_EQ(d.region_start(3, 2), std::size_t(2));
        }
    }

    // made-up layouts: one to three levels of up to four domains, each
    // either in runs (contiguous) or in any order
    void check_random()
    {
        std::mt19937 gen(8540);
        for (int i = 0; i != 300; ++i)
        {
            std::size_t const n = 2 + gen() % 11;
            std::size_t const num_levels = 1 + gen() % 3;
            levels_type levels;
            for (std::size_t l = 0; l != num_levels; ++l)
            {
                std::size_t const domains = 1 + gen() % 4;
                std::vector<std::size_t> ids(n);
                if (gen() % 2 == 0)
                {
                    for (auto& id : ids)
                        id = gen() % domains;
                }
                else
                {
                    for (std::size_t s = 0; s != n; ++s)
                        ids[s] = s * domains / n;
                }
                levels.push_back(std::move(ids));
            }
            check_layout(levels, n, "layout " + std::to_string(i));
        }
    }
}    // namespace

int main()
{
    check_examples();
    check_random();
    return hpx::util::report_errors();
}
