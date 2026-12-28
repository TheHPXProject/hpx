//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace engine = hpx::collectives::detail::engine;

namespace {

    std::vector<std::uint32_t> roots_for(std::uint32_t n)
    {
        if (n <= 17)
        {
            std::vector<std::uint32_t> roots;
            roots.reserve(n);
            for (std::uint32_t root = 0; root != n; ++root)
            {
                roots.push_back(root);
            }
            return roots;
        }
        return {0, 1, n / 2, n - 1};
    }

    std::vector<std::string> site_values(std::uint32_t n)
    {
        std::vector<std::string> values;
        values.reserve(n);
        for (std::uint32_t site = 0; site != n; ++site)
        {
            values.push_back("v" + std::to_string(site));
        }
        return values;
    }

    std::string prefix_join(std::uint32_t begin, std::uint32_t end)
    {
        std::string result;
        for (std::uint32_t site = begin; site != end; ++site)
        {
            if (!result.empty())
            {
                result += "+";
            }
            result += std::to_string(site);
        }
        return result;
    }

    template <typename Generator>
    std::vector<engine::program> make_table(
        std::uint32_t n, Generator&& generator)
    {
        std::vector<engine::program> table;
        table.reserve(n);
        for (std::uint32_t site = 0; site != n; ++site)
        {
            table.push_back(generator(site));
        }
        return table;
    }

    void check_programs(
        std::uint32_t n, std::vector<engine::program> const& programs)
    {
        HPX_TEST_EQ(static_cast<std::size_t>(n), programs.size());
        if (programs.empty())
        {
            return;
        }
        if (n <= 1)
        {
            HPX_TEST(programs[0].rounds.empty());
        }

        std::size_t const num_rounds = programs[0].rounds.size();
        for (std::uint32_t site = 0; site != n; ++site)
        {
            HPX_TEST_EQ(programs[site].num_sites, n);
            HPX_TEST_EQ(programs[site].this_site, site);
            HPX_TEST_EQ(programs[site].rounds.size(), num_rounds);
        }

        for (std::size_t r = 0; r != num_rounds; ++r)
        {
            std::vector<std::vector<bool>> send_edge(
                n, std::vector<bool>(n, false));
            std::vector<std::vector<bool>> recv_edge(
                n, std::vector<bool>(n, false));

            for (std::uint32_t site = 0; site != n; ++site)
            {
                engine::step const& st = programs[site].rounds[r];
                for (std::uint32_t peer : st.send_to)
                {
                    HPX_TEST(peer < n);
                    if (peer < n)
                    {
                        HPX_TEST(peer != site);
                        HPX_TEST(!send_edge[site][peer]);
                        send_edge[site][peer] = true;
                    }
                }
                for (std::uint32_t peer : st.recv_from)
                {
                    HPX_TEST(peer < n);
                    if (peer < n)
                    {
                        HPX_TEST(peer != site);
                        HPX_TEST(!recv_edge[site][peer]);
                        recv_edge[site][peer] = true;
                    }
                }
            }

            for (std::uint32_t from = 0; from != n; ++from)
            {
                for (std::uint32_t to = 0; to != n; ++to)
                {
                    HPX_TEST(send_edge[from][to] == recv_edge[to][from]);
                }
            }
        }
    }

    template <typename T, typename Fold, typename LeftFold>
    std::vector<T> simulate_scalar(std::vector<engine::program> const& programs,
        std::vector<T> const& initial, Fold&& fold, LeftFold&& left_fold)
    {
        std::size_t const n = initial.size();
        std::size_t const num_rounds =
            programs.empty() ? 0 : programs[0].rounds.size();
        std::vector<T> acc = initial;

        for (std::size_t r = 0; r != num_rounds; ++r)
        {
            std::vector<T> const before = acc;
            std::vector<T> next = acc;
            for (std::uint32_t site = 0; site != n; ++site)
            {
                engine::step const& st = programs[site].rounds[r];
                switch (st.combine)
                {
                case engine::combine_kind::none:
                    next[site] = before[site];
                    break;
                case engine::combine_kind::reduce:
                {
                    std::vector<std::uint32_t> participants = st.recv_from;
                    participants.push_back(site);
                    std::sort(participants.begin(), participants.end());
                    T value = before[participants[0]];
                    for (std::size_t i = 1; i != participants.size(); ++i)
                    {
                        value = fold(value, before[participants[i]]);
                    }
                    next[site] = std::move(value);
                    break;
                }
                case engine::combine_kind::ordered_left:
                {
                    T value = before[site];
                    for (std::uint32_t sender : st.recv_from)
                    {
                        value = left_fold(before[sender], value);
                    }
                    next[site] = std::move(value);
                    break;
                }
                case engine::combine_kind::take:
                {
                    T value = before[site];
                    for (std::uint32_t sender : st.recv_from)
                    {
                        value = before[sender];
                    }
                    next[site] = std::move(value);
                    break;
                }
                case engine::combine_kind::place:
                    HPX_TEST(false);
                    break;
                }
            }
            acc = std::move(next);
        }
        return acc;
    }

    std::vector<std::vector<std::string>> simulate_place_gather(
        std::vector<engine::program> const& programs,
        std::vector<std::string> const& values)
    {
        std::size_t const n = values.size();
        std::size_t const num_rounds =
            programs.empty() ? 0 : programs[0].rounds.size();
        std::vector<std::string> acc = values;
        std::vector<std::vector<std::string>> placed(
            n, std::vector<std::string>(n));
        for (std::uint32_t site = 0; site != n; ++site)
        {
            placed[site][site] = values[site];
        }

        for (std::size_t r = 0; r != num_rounds; ++r)
        {
            std::vector<std::string> const before = acc;
            for (std::uint32_t site = 0; site != n; ++site)
            {
                engine::step const& st = programs[site].rounds[r];
                HPX_TEST(!st.scatter_slice);
                if (st.combine == engine::combine_kind::place)
                {
                    for (std::uint32_t sender : st.recv_from)
                    {
                        placed[site][sender] = before[sender];
                    }
                }
                else
                {
                    HPX_TEST(st.combine == engine::combine_kind::none);
                    acc[site] = before[site];
                }
            }
        }
        return placed;
    }

    std::vector<std::string> simulate_scatter(
        std::vector<engine::program> const& programs,
        std::vector<std::string> const& values)
    {
        std::size_t const n = values.size();
        std::size_t const num_rounds =
            programs.empty() ? 0 : programs[0].rounds.size();
        std::uint32_t const root = programs.empty() ? 0 : programs[0].root;

        std::vector<std::string> acc(n);
        acc[root] = values[root];

        for (std::size_t r = 0; r != num_rounds; ++r)
        {
            std::vector<std::string> const before = acc;
            std::vector<std::vector<std::string>> messages(
                n, std::vector<std::string>(n));
            std::vector<std::vector<bool>> has_message(
                n, std::vector<bool>(n, false));

            for (std::uint32_t sender = 0; sender != n; ++sender)
            {
                engine::step const& st = programs[sender].rounds[r];
                for (std::uint32_t dst : st.send_to)
                {
                    if (dst < n)
                    {
                        if (st.scatter_slice)
                        {
                            std::uint32_t const index = st.payload_index + dst;
                            HPX_TEST(index < n);
                            if (index < n)
                            {
                                messages[dst][sender] = values[index];
                            }
                        }
                        else
                        {
                            messages[dst][sender] = before[sender];
                        }
                        has_message[dst][sender] = true;
                    }
                }
            }

            for (std::uint32_t site = 0; site != n; ++site)
            {
                engine::step const& st = programs[site].rounds[r];
                if (st.combine == engine::combine_kind::take)
                {
                    for (std::uint32_t sender : st.recv_from)
                    {
                        if (sender < n)
                        {
                            HPX_TEST(has_message[site][sender]);
                            if (has_message[site][sender])
                            {
                                acc[site] = messages[site][sender];
                            }
                        }
                    }
                }
                else
                {
                    HPX_TEST(st.combine == engine::combine_kind::none);
                    acc[site] = before[site];
                }
            }
        }
        return acc;
    }

    std::vector<std::vector<std::string>> simulate_sliced_all_pairs(
        std::vector<engine::program> const& programs,
        std::vector<std::vector<std::string>> const& matrix)
    {
        std::size_t const n = matrix.size();
        std::size_t const num_rounds =
            programs.empty() ? 0 : programs[0].rounds.size();
        std::vector<std::vector<std::string>> placed(
            n, std::vector<std::string>(n));
        for (std::uint32_t site = 0; site != n; ++site)
        {
            placed[site][site] = matrix[site][site];
        }

        for (std::size_t r = 0; r != num_rounds; ++r)
        {
            std::vector<std::vector<std::string>> messages(
                n, std::vector<std::string>(n));
            std::vector<std::vector<bool>> has_message(
                n, std::vector<bool>(n, false));

            for (std::uint32_t sender = 0; sender != n; ++sender)
            {
                engine::step const& st = programs[sender].rounds[r];
                HPX_TEST(st.scatter_slice);
                for (std::uint32_t dst : st.send_to)
                {
                    if (dst < n)
                    {
                        std::uint32_t const index = st.payload_index + dst;
                        HPX_TEST(index < n);
                        if (index < n)
                        {
                            messages[dst][sender] = matrix[sender][index];
                        }
                        has_message[dst][sender] = true;
                    }
                }
            }

            for (std::uint32_t site = 0; site != n; ++site)
            {
                engine::step const& st = programs[site].rounds[r];
                HPX_TEST(st.combine == engine::combine_kind::place);
                if (st.combine == engine::combine_kind::place)
                {
                    for (std::uint32_t sender : st.recv_from)
                    {
                        if (sender < n)
                        {
                            HPX_TEST(has_message[site][sender]);
                            if (has_message[site][sender])
                            {
                                placed[site][sender] = messages[site][sender];
                            }
                        }
                    }
                }
            }
        }
        return placed;
    }

    void check_dissemination_dependencies(
        std::vector<engine::program> const& programs, std::uint32_t n)
    {
        std::size_t const num_rounds =
            programs.empty() ? 0 : programs[0].rounds.size();
        std::vector<std::vector<bool>> known(n, std::vector<bool>(n, false));
        for (std::uint32_t site = 0; site != n; ++site)
        {
            known[site][site] = true;
        }

        for (std::size_t r = 0; r != num_rounds; ++r)
        {
            std::vector<std::vector<bool>> const before = known;
            for (std::uint32_t sender = 0; sender != n; ++sender)
            {
                engine::step const& st = programs[sender].rounds[r];
                for (std::uint32_t dst : st.send_to)
                {
                    if (dst < n)
                    {
                        for (std::uint32_t src = 0; src != n; ++src)
                        {
                            if (before[sender][src])
                            {
                                known[dst][src] = true;
                            }
                        }
                    }
                }
            }
        }

        for (std::uint32_t site = 0; site != n; ++site)
        {
            for (std::uint32_t src = 0; src != n; ++src)
            {
                HPX_TEST(known[site][src]);
            }
        }
    }

    template <typename F>
    void expect_bad_parameter(F&& f)
    {
        bool caught = false;
        try
        {
            f();
        }
        catch (hpx::exception const& e)
        {
            caught = true;
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
        }
        HPX_TEST(caught);
    }

    void test_errors()
    {
        expect_bad_parameter([] { engine::recursive_multiplying(4, 4); });
        expect_bad_parameter([] { engine::recursive_multiplying(4, 0, 1); });
        expect_bad_parameter([] { engine::recursive_multiplying(4, 0, 0); });
        expect_bad_parameter([] { engine::recursive_multiplying(1, 0, 1); });

        expect_bad_parameter([] { engine::binomial_broadcast(4, 4, 0); });
        expect_bad_parameter([] { engine::binomial_broadcast(4, 0, 4); });
        expect_bad_parameter([] { engine::star_gather(4, 4, 0); });
        expect_bad_parameter([] { engine::star_gather(4, 0, 4); });
        expect_bad_parameter([] { engine::star_scatter(4, 4, 0); });
        expect_bad_parameter([] { engine::star_scatter(4, 0, 4); });
        expect_bad_parameter([] { engine::all_pairs(4, 4, false); });
        expect_bad_parameter([] { engine::kogge_stone_inclusive_scan(4, 4); });
        expect_bad_parameter([] { engine::kogge_stone_exclusive_scan(4, 4); });
        expect_bad_parameter([] { engine::dissemination_barrier(4, 4); });
    }

    void test_size(std::uint32_t n)
    {
        std::vector<std::uint32_t> const roots = roots_for(n);

        // Recursive multiplying: exact sum of all contributions at all sites.
        for (std::uint32_t radix : {2u, 3u, 4u})
        {
            auto table = make_table(n, [n, radix](std::uint32_t site) {
                return engine::recursive_multiplying(n, site, radix);
            });
            check_programs(n, table);

            std::vector<std::int64_t> initial;
            initial.reserve(n);
            std::int64_t expected = 0;
            for (std::uint32_t site = 0; site != n; ++site)
            {
                std::int64_t const value =
                    static_cast<std::int64_t>(site) * 7 + 3;
                initial.push_back(value);
                expected += value;
            }
            auto const acc = simulate_scalar(
                table, initial,
                [](std::int64_t a, std::int64_t b) { return a + b; },
                [](std::int64_t incoming, std::int64_t acc_value) {
                    return incoming + acc_value;
                });
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST_EQ(acc[site], expected);
            }

            // Associative non-commutative reduction: contiguous-interval
            // folding must preserve exact global rank order 0..n-1.
            std::vector<std::string> str_initial;
            str_initial.reserve(n);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                str_initial.push_back(std::to_string(site));
            }
            auto const str_acc = simulate_scalar(
                table, str_initial,
                [](std::string const& a, std::string const& b) {
                    return a + "+" + b;
                },
                [](std::string const& incoming, std::string const& acc_value) {
                    return incoming + "+" + acc_value;
                });
            std::string const expected_str = prefix_join(0, n);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST_EQ(str_acc[site], expected_str);
            }
        }

        // Binomial broadcast: every site receives the root value.
        for (std::uint32_t root : roots)
        {
            auto table = make_table(n, [n, root](std::uint32_t site) {
                return engine::binomial_broadcast(n, site, root);
            });
            check_programs(n, table);

            std::vector<std::string> const values = site_values(n);
            auto const acc = simulate_scalar(
                table, values,
                [](std::string const& a, std::string const& b) {
                    return a + b;
                },
                [](std::string const& incoming, std::string const& acc_value) {
                    return incoming + acc_value;
                });
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST_EQ(acc[site], values[root]);
            }

            // Every site except the root receives exactly once.
            for (engine::program const& p : table)
            {
                std::size_t receives = 0;
                for (engine::step const& st : p.rounds)
                {
                    receives += st.recv_from.size();
                }
                HPX_TEST_EQ(receives, std::size_t(p.this_site == root ? 0 : 1));
            }

            // Every aligned block of sites (e.g. the localities of one node)
            // is entered by one message only, for any root.
            for (std::uint32_t block : {2u, 4u, 8u, 16u})
            {
                std::uint32_t crossing = 0;
                for (engine::program const& p : table)
                {
                    for (engine::step const& st : p.rounds)
                    {
                        for (std::uint32_t peer : st.send_to)
                        {
                            if (peer / block != p.this_site / block)
                            {
                                ++crossing;
                            }
                        }
                    }
                }
                HPX_TEST_EQ(crossing, (n - 1) / block);
            }
        }

        // Star gather: root collects every site's value by sender.
        for (std::uint32_t root : roots)
        {
            auto table = make_table(n, [n, root](std::uint32_t site) {
                return engine::star_gather(n, site, root);
            });
            check_programs(n, table);

            std::vector<std::string> const values = site_values(n);
            auto const placed = simulate_place_gather(table, values);
            HPX_TEST(placed[root] == values);
        }

        // Star scatter: each site receives the element indexed by its rank.
        for (std::uint32_t root : roots)
        {
            auto table = make_table(n, [n, root](std::uint32_t site) {
                return engine::star_scatter(n, site, root);
            });
            check_programs(n, table);

            std::vector<std::string> const values = site_values(n);
            auto const result = simulate_scatter(table, values);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST_EQ(result[site], values[site]);
            }
        }

        // All pairs, gather mode: every site gets every value by sender.
        {
            auto table = make_table(n, [n](std::uint32_t site) {
                return engine::all_pairs(n, site, false);
            });
            check_programs(n, table);

            std::vector<std::string> const values = site_values(n);
            auto const placed = simulate_place_gather(table, values);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST(placed[site] == values);
            }
        }

        // All pairs, sliced mode: transpose the source/destination matrix.
        {
            auto table = make_table(n, [n](std::uint32_t site) {
                return engine::all_pairs(n, site, true);
            });
            check_programs(n, table);

            std::vector<std::vector<std::string>> matrix(
                n, std::vector<std::string>(n));
            for (std::uint32_t src = 0; src != n; ++src)
            {
                for (std::uint32_t dst = 0; dst != n; ++dst)
                {
                    matrix[src][dst] = "M(" + std::to_string(src) + "," +
                        std::to_string(dst) + ")";
                }
            }
            auto const placed = simulate_sliced_all_pairs(table, matrix);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                for (std::uint32_t src = 0; src != n; ++src)
                {
                    HPX_TEST_EQ(placed[site][src], matrix[src][site]);
                }
            }
        }

        // Inclusive scan: ordered prefixes prove non-commutative order.
        {
            auto table = make_table(n, [n](std::uint32_t site) {
                return engine::kogge_stone_inclusive_scan(n, site);
            });
            check_programs(n, table);

            std::vector<std::string> initial;
            initial.reserve(n);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                initial.push_back(std::to_string(site));
            }
            auto const acc = simulate_scalar(
                table, initial,
                [](std::string const& a, std::string const& b) {
                    return a + b;
                },
                [](std::string const& incoming, std::string const& acc_value) {
                    return incoming + "+" + acc_value;
                });
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST_EQ(acc[site], prefix_join(0, site + 1));
            }
        }

        // Exclusive scan: shift first, then ordered prefixes on sites 1..n-1.
        {
            auto table = make_table(n, [n](std::uint32_t site) {
                return engine::kogge_stone_exclusive_scan(n, site);
            });
            check_programs(n, table);

            std::vector<std::string> initial;
            initial.reserve(n);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                initial.push_back(std::to_string(site));
            }
            auto const shifted = simulate_scalar(
                table, initial,
                [](std::string const& a, std::string const& b) {
                    return a + b;
                },
                [](std::string const& incoming, std::string const& acc_value) {
                    return incoming + "+" + acc_value;
                });

            HPX_TEST_EQ(shifted[0], initial[0]);
            for (std::uint32_t site = 1; site != n; ++site)
            {
                HPX_TEST_EQ(shifted[site], prefix_join(0, site));
            }
        }

        // Dissemination barrier: every site depends transitively on all sites.
        {
            auto table = make_table(n, [n](std::uint32_t site) {
                return engine::dissemination_barrier(n, site);
            });
            check_programs(n, table);
            check_dissemination_dependencies(table, n);
        }
    }
}    // namespace

int main()
{
    std::vector<std::uint32_t> const sizes = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 70};
    for (std::uint32_t n : sizes)
    {
        test_size(n);
    }
    test_errors();
    return hpx::util::report_errors();
}

#endif    // !HPX_COMPUTE_DEVICE_CODE
