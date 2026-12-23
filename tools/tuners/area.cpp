//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/format.hpp>

#include <hpx/modules/runtime_local.hpp>

#include "area.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace hpx_tune {

    namespace {

        // in a function, so that it exists before the first registrar runs,
        // whatever the order of the static initialization of the files
        std::vector<area>& areas()
        {
            static std::vector<area> registered;
            return registered;
        }
    }    // namespace

    std::vector<area> registered_areas()
    {
        std::vector<area> sorted = areas();
        std::stable_sort(
            sorted.begin(), sorted.end(), [](area const& lhs, area const& rhs) {
                return lhs.order < rhs.order;
            });
        return sorted;
    }

    namespace {

        constexpr std::string_view ini_option = "--hpx:ini=";
        constexpr std::string_view forced = "!=";
        constexpr std::string_view with = "with ";
    }    // namespace

    std::vector<std::string> settings_options(
        std::vector<hpx::tuning::ini_section> const& sections)
    {
        std::vector<std::string> settings;
        for (hpx::tuning::ini_section const& section : sections)
        {
            for (hpx::tuning::tuned_setting const& s : section.settings)
            {
                // forced: the runtime may not know the key yet
                settings.push_back(std::string(ini_option) + s.key +
                    std::string(forced) + s.value);
            }
        }
        return settings;
    }

    std::vector<std::string> earlier_settings(
        area_context const& context, std::vector<std::string> const& areas)
    {
        std::vector<std::string> settings;
        for (earlier_area const& earlier : context.earlier)
        {
            if (std::find(areas.begin(), areas.end(), earlier.name) ==
                areas.end())
            {
                continue;
            }
            std::vector<std::string> const options =
                settings_options(earlier.sections);
            settings.insert(settings.end(), options.begin(), options.end());
        }
        return settings;
    }

    void print_earlier_settings(
        int argc, char* argv[], std::string const& prefix)
    {
        for (int i = 1; i < argc; ++i)
        {
            std::string_view const arg = argv[i];
            if (arg.substr(0, ini_option.size()) != ini_option)
                continue;
            std::string_view const setting = arg.substr(ini_option.size());
            auto const at = setting.find(forced);
            if (at == std::string_view::npos)
                continue;
            std::string const key(setting.substr(0, at));
            hpx::util::format_to(std::cout, "{}{}{}={}\n", prefix, with, key,
                hpx::get_config_entry(key, ""));
        }
        std::cout << std::flush;
    }

    std::vector<std::string> missing_earlier_settings(
        std::vector<std::string> const& settings,
        std::vector<std::string> const& lines)
    {
        std::vector<std::string> missing;
        for (std::string const& option : settings)
        {
            std::string_view const setting =
                std::string_view(option).substr(ini_option.size());
            auto const at = setting.find(forced);
            std::string_view const key = setting.substr(0, at);
            std::string_view const value = setting.substr(at + forced.size());

            std::string seen = "nothing";
            for (std::string_view line : lines)
            {
                if (line.substr(0, with.size()) != with)
                    continue;
                line.remove_prefix(with.size());
                if (line.size() > key.size() &&
                    line.substr(0, key.size()) == key &&
                    line[key.size()] == '=')
                {
                    seen = line.substr(key.size() + 1);
                    break;
                }
            }
            if (seen != value)
            {
                missing.push_back(hpx::util::format(
                    "{}: given {}, the child has {}", key, value, seen));
            }
        }
        return missing;
    }

    area_registrar::area_registrar(area a)
    {
        if (a.name.empty() || a.tune == nullptr)
            throw std::logic_error("hpx_tune: an area needs a name and tune");
        for (area const& registered : areas())
        {
            if (registered.name == a.name)
            {
                throw std::logic_error(hpx::util::format(
                    "hpx_tune: area '{}' registered twice", a.name));
            }
        }
        areas().push_back(HPX_MOVE(a));
    }
}    // namespace hpx_tune
