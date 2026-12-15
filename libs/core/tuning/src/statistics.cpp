//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/tuning/statistics.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace hpx::tuning {

    namespace {

        // the value at quantile p of sorted values, interpolated linearly
        double quantile(std::vector<double> const& sorted, double const p)
        {
            double const pos = p * static_cast<double>(sorted.size() - 1);
            auto const lower = static_cast<std::size_t>(std::floor(pos));
            std::size_t const upper = (std::min) (lower + 1, sorted.size() - 1);
            double const frac = pos - static_cast<double>(lower);
            return sorted[lower] + frac * (sorted[upper] - sorted[lower]);
        }
    }    // namespace

    summary summarize(std::vector<double> values)
    {
        summary s;
        if (values.empty())
            return s;

        std::sort(values.begin(), values.end());
        s.count = values.size();
        s.min = values.front();
        s.q1 = quantile(values, 0.25);
        s.median = quantile(values, 0.5);
        s.q3 = quantile(values, 0.75);
        s.p90 = quantile(values, 0.9);
        s.max = values.back();
        return s;
    }

    double rank_test_larger_p(
        std::vector<double> const& smaller, std::vector<double> const& larger)
    {
        std::size_t const n1 = smaller.size();
        std::size_t const n2 = larger.size();
        if (n1 == 0 || n2 == 0)
            return 1.0;

        // the ranks of all values together, ties at their mean rank
        std::vector<std::pair<double, bool>> all;    // value, from larger
        all.reserve(n1 + n2);
        for (double const v : smaller)
            all.emplace_back(v, false);
        for (double const v : larger)
            all.emplace_back(v, true);
        std::sort(all.begin(), all.end(),
            [](auto const& a, auto const& b) { return a.first < b.first; });

        double rank_sum = 0.0;    // of larger
        double ties = 0.0;        // sum of t^3 - t over the groups of ties
        for (std::size_t i = 0; i != all.size();)
        {
            std::size_t j = i;
            while (j != all.size() && all[j].first == all[i].first)
                ++j;
            double const t = static_cast<double>(j - i);
            double const rank = (static_cast<double>(i + 1 + j)) / 2.0;
            for (std::size_t k = i; k != j; ++k)
            {
                if (all[k].second)
                    rank_sum += rank;
            }
            ties += t * t * t - t;
            i = j;
        }

        double const m1 = static_cast<double>(n1);
        double const m2 = static_cast<double>(n2);
        double const n = m1 + m2;
        double const u = rank_sum - m2 * (m2 + 1.0) / 2.0;
        double const variance =
            m1 * m2 / 12.0 * ((n + 1.0) - ties / (n * (n - 1.0)));
        if (variance <= 0.0)
            return 1.0;
        // with a continuity correction, towards no difference
        double const z = (u - m1 * m2 / 2.0 - 0.5) / std::sqrt(variance);
        return 0.5 * std::erfc(z / std::sqrt(2.0));
    }
}    // namespace hpx::tuning
