//  Copyright (c) 2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/command_line_handling_local/config/defines.hpp>

#if defined(HPX_COMMAND_LINE_HANDLING_HAVE_JSON_CONFIGURATION_FILES)

#include <hpx/command_line_handling_local/json_config_file.hpp>
#include <hpx/command_line_handling_local/parse_command_line_local.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/program_options.hpp>

#include <fstream>
#include <iostream>
#include <string>
#include <typeinfo>
#include <vector>

#include <nlohmann/json.hpp>

namespace hpx::local::detail {

    namespace {

        // Whether 'true' and 'false' have to be given as the value of an
        // option: if its value is a bool, or if it can't be given without a
        // value. All others are switches, they are given if they are 'true'.
        bool needs_boolean_value(
            hpx::program_options::options_description const& desc,
            std::string const& key)
        {
            using hpx::program_options::typed_value_base;

            auto const* option = desc.find_nothrow(key, false);
            if (option == nullptr)
            {
                return false;
            }

            auto const semantic = option->semantic();
            auto const* typed =
                dynamic_cast<typed_value_base const*>(semantic.get());
            return semantic->min_tokens() != 0 ||
                (semantic->max_tokens() != 0 && typed != nullptr &&
                    typed->value_type() == typeid(bool));
        }

        void generate_option(std::vector<std::string>& options,
            hpx::program_options::options_description const& desc,
            std::string const& key, nlohmann::json const& value)
        {
            if (value.is_array())
            {
                for (auto const& element : value)
                {
                    generate_option(options, desc, key, element);
                }
            }
            else if (value.is_object())
            {
                for (auto const& element : value.items())
                {
                    generate_option(options, desc,
                        hpx::util::format("{}:{}", key, element.key()),
                        element.value());
                }
            }
            else if (value.is_boolean() && !needs_boolean_value(desc, key))
            {
                if (value.get<bool>())
                {
                    options.push_back(hpx::util::format("--{}", key));
                }
            }
            else
            {
                // dump gives numbers with all their digits
                options.push_back(hpx::util::format("--{}={}", key,
                    value.is_string()   ? value.get<std::string>() :
                        value.is_null() ? std::string() :
                                          value.dump()));
            }
        }
    }    // namespace

    std::vector<std::string> read_json_config_file_options(
        std::string const& filename,
        hpx::program_options::options_description const& desc,
        util::commandline_error_mode error_mode)
    {
        nlohmann::json j;

        {
            std::ifstream ifs(filename.c_str());
            if (!ifs.is_open())
            {
                if (as_bool(error_mode &
                        util::commandline_error_mode::
                            report_missing_config_file))
                {
                    std::cerr
                        << "read_json_config_file_options: command line "
                           "warning: command line options file not found ("
                        << filename << ")" << std::endl;
                }
                return {};
            }
            j = nlohmann::json::parse(ifs, nullptr, true, true);
        }

        std::vector<std::string> options;
        for (auto const& element : j.items())
        {
            generate_option(options, desc, element.key(), element.value());
        }
        return options;
    }
}    // namespace hpx::local::detail

#endif
