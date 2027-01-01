//  Copyright (c) 2027 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <cstddef>
#include <iomanip>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace boost { namespace inspect {

    // The command line options of this tool: switches ("--all", "-a"), options
    // with a value ("--output=file", "--output file", "-o file", "-ofile"),
    // and arguments that belong to no option. Long names can be shortened as
    // long as they stay unique. Switches with a short name can
    // be combined ("-tb"). "--" ends the options.
    class command_line
    {
    public:
        // short_name is 0 if the option has none
        void add_switch(std::string name, char const short_name, bool& target,
            std::string description)
        {
            options_.push_back({std::move(name), short_name, &target, nullptr,
                std::move(description)});
        }

        void add_value(std::string name, char const short_name,
            std::string& target, std::string description)
        {
            options_.push_back({std::move(name), short_name, nullptr, &target,
                std::move(description)});
        }

        // Returns the arguments that belong to no option, throws
        // std::invalid_argument if the command line is not valid.
        std::vector<std::string> parse(
            std::vector<std::string> const& arguments) const
        {
            std::vector<std::string> positional;
            for (std::size_t i = 0; i != arguments.size(); ++i)
            {
                std::string const& argument = arguments[i];
                if (argument == "--")
                {
                    positional.insert(positional.end(),
                        arguments.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                        arguments.end());
                    break;
                }

                if (argument.compare(0, 2, "--") == 0)
                {
                    parse_long(arguments, i);
                }
                else if (argument.size() > 1 && argument[0] == '-')
                {
                    parse_short(arguments, i);
                }
                else
                {
                    positional.push_back(argument);
                }
            }
            return positional;
        }

        void print(std::ostream& out) const
        {
            for (option const& o : options_)
            {
                std::string names = "  ";
                if (o.short_name != 0)
                {
                    names += std::string("-") + o.short_name + " [ --" +
                        o.name + " ]";
                }
                else
                {
                    names += "--" + o.name;
                }
                if (o.value != nullptr)
                {
                    names += " arg";
                }
                out << std::left << std::setw(25) << names << ' '
                    << o.description << '\n';
            }
        }

    private:
        struct option
        {
            std::string name;
            char short_name;
            bool* flag;            // null for an option with a value
            std::string* value;    // null for a switch
            std::string description;
        };

        // Does the argument start like one of the options? "-5" doesn't.
        bool is_option(std::string const& argument) const
        {
            if (argument.size() < 2 || argument[0] != '-')
            {
                return false;
            }
            for (option const& o : options_)
            {
                if (argument[1] == '-' ?
                        argument.substr(2, argument.find('=') - 2) == o.name :
                        argument[1] == o.short_name)
                {
                    return true;
                }
            }
            return false;
        }

        std::string next_argument(
            std::vector<std::string> const& arguments, std::size_t& i) const
        {
            // "--output=-a" allows for a value that looks like an option
            if (i + 1 == arguments.size() || is_option(arguments[i + 1]))
            {
                throw std::invalid_argument(
                    "the option '" + arguments[i] + "' needs a value");
            }
            return arguments[++i];
        }

        void parse_long(
            std::vector<std::string> const& arguments, std::size_t& i) const
        {
            std::string const argument = arguments[i];
            std::size_t const assign = argument.find('=');
            std::string const name = argument.substr(
                2, assign == std::string::npos ? assign : assign - 2);

            option const& o = find(name, argument);
            if (o.value != nullptr)
            {
                *o.value = assign != std::string::npos ?
                    argument.substr(assign + 1) :
                    next_argument(arguments, i);
            }
            else if (assign != std::string::npos)
            {
                throw std::invalid_argument(
                    "the option '--" + o.name + "' doesn't take a value");
            }
            else
            {
                *o.flag = true;
            }
        }

        // A name can be shortened as long as it stays unique.
        option const& find(
            std::string const& name, std::string const& argument) const
        {
            option const* found = nullptr;
            for (option const& o : options_)
            {
                if (o.name == name)
                {
                    return o;
                }
                if (!name.empty() && o.name.compare(0, name.size(), name) == 0)
                {
                    if (found != nullptr)
                    {
                        throw std::invalid_argument("the option '" + argument +
                            "' is ambiguous: '--" + found->name + "', '--" +
                            o.name + "'");
                    }
                    found = &o;
                }
            }
            if (found == nullptr)
            {
                throw std::invalid_argument(
                    "unknown option '" + argument + "'");
            }
            return *found;
        }

        void parse_short(
            std::vector<std::string> const& arguments, std::size_t& i) const
        {
            std::string const argument = arguments[i];
            for (std::size_t pos = 1; pos != argument.size(); ++pos)
            {
                option const* found = nullptr;
                for (option const& o : options_)
                {
                    if (o.short_name == argument[pos])
                    {
                        found = &o;
                    }
                }
                if (found == nullptr)
                {
                    throw std::invalid_argument(
                        "unknown option '" + argument + "'");
                }
                if (found->value != nullptr)
                {
                    *found->value = pos + 1 != argument.size() ?
                        argument.substr(pos + 1) :
                        next_argument(arguments, i);
                    return;
                }
                *found->flag = true;
            }
        }

        std::vector<option> options_;
    };
}}    // namespace boost::inspect
