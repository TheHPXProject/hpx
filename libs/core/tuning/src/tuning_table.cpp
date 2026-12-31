//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/tuning/ini_file.hpp>
#include <hpx/tuning/tuning_table.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace hpx::tuning {

    std::string section_name(tuning_row const& row)
    {
        std::string const tuner = row.tuner.empty() ? "none" : row.tuner;
        std::string name = "hpx.idle_tuning." + row.scheduler + "." + tuner;
        if (row.pool_size != any_pool_size)
            name += "." + std::to_string(row.pool_size);
        return name;
    }

    std::vector<ini_section> to_sections(std::vector<tuning_row> const& rows)
    {
        std::vector<ini_section> sections;
        sections.reserve(rows.size());
        for (tuning_row const& row : rows)
        {
            ini_section section{section_name(row), row.settings};

            // a row holds the settings under their keys
            // (hpx.min_idle_backoff_time), the runtime reads them from the
            // row's section (hpx.idle_tuning.<...>.min_idle_backoff_time);
            // the tuner's settings likewise, in the section of their part
            // (hpx.scheduler_tuner.adaptive-spin.wake_cost,
            // hpx.idle_tuning.<...>.adaptive-spin.wake_cost)
            constexpr std::string_view prefix = "hpx.";
            constexpr std::string_view tuner_prefix = "hpx.scheduler_tuner.";
            for (tuned_setting& s : section.settings)
            {
                std::string_view const key = s.key;
                if (key.substr(0, tuner_prefix.size()) == tuner_prefix &&
                    std::count(
                        key.begin() + tuner_prefix.size(), key.end(), '.') <= 1)
                {
                    s.key =
                        section.name + "." + s.key.substr(tuner_prefix.size());
                }
                else if (key.substr(0, prefix.size()) == prefix &&
                    key.find('.', prefix.size()) == std::string_view::npos)
                {
                    s.key = section.name + "." + s.key.substr(prefix.size());
                }
            }
            sections.push_back(HPX_MOVE(section));
        }
        return sections;
    }

    std::string to_ini(std::vector<tuning_row> const& rows,
        std::vector<std::string> const& comments, int const year)
    {
        return to_ini(to_sections(rows), comments, year);
    }
}    // namespace hpx::tuning
