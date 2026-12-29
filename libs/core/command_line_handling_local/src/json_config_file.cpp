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
#include <string_view>
#include <typeinfo>
#include <vector>

#include <nlohmann/json.hpp>

namespace hpx::local::detail {

    namespace {

        // An option for one locality only (hpx:<locality>:name) has the
        // description of hpx:name
        std::string remove_locality(std::string const& key)
        {
            constexpr std::string_view prefix = "hpx:";
            if (key.starts_with(prefix))
            {
                auto const end =
                    key.find_first_not_of("0123456789", prefix.size());
                if (end != std::string::npos && end != prefix.size() &&
                    key[end] == ':')
                {
                    return hpx::util::format("hpx:{}", key.substr(end + 1));
                }
            }
            return key;
        }

        // Finds the description of an option as the command line parser does,
        // which accepts abbreviations. If the name is ambiguous, there is
        // none, and the parser reports the error if the option is given.
        hpx::program_options::option_description const* find_description(
            hpx::program_options::options_description const& desc,
            std::string const& key)
        {
            try
            {
                return desc.find_nothrow(remove_locality(key), true);
            }
            catch (hpx::program_options::ambiguous_option const&)
            {
                return nullptr;
            }
        }

        // Whether 'true' and 'false' have to be given as the value of an
        // option: if its value is a bool, or if it can't be given without a
        // value. All others are switches, they are given if they are 'true'.
        bool needs_boolean_value(
            hpx::program_options::options_description const& desc,
            std::string const& key)
        {
            using hpx::program_options::typed_value_base;

            auto const* option = find_description(desc, key);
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

        // Numbers have all their digits. An integral number is accepted by
        // options with an integer as their value, also if it is spelled 42.0.
        std::string to_text(nlohmann::json const& value)
        {
            if (value.is_null())
            {
                return {};
            }
            if (value.is_string())
            {
                return value.get<std::string>();
            }

            std::string text = value.dump();
            if (value.is_number_float() && text.ends_with(".0"))
            {
                text.resize(text.size() - 2);
            }
            return text;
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
                options.push_back(
                    hpx::util::format("--{}={}", key, to_text(value)));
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
