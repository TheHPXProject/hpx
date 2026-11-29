//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/tuning/host_fingerprint.hpp>
#include <hpx/tuning/ini_file.hpp>
#include <hpx/tuning/machine_description.hpp>
#include <hpx/tuning/tuned_setting.hpp>
#include <hpx/version.hpp>

#include <charconv>
#include <cstddef>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace hpx::tuning {

    namespace {

        // a value as HPX's ini reader gives it back: every '#' (the start of
        // a comment there, which nothing escapes) written as "%23", a line
        // break inside it as a blank (the reader reads a value up to the
        // end of its line), and without the white space around it, which
        // the reader drops
        std::string normalized_value(std::string_view const value)
        {
            std::size_t const first = value.find_first_not_of(" \t\r\n");
            if (first == std::string_view::npos)
                return {};
            std::size_t const last = value.find_last_not_of(" \t\r\n");

            std::string result;
            result.reserve(last - first + 1);
            for (char const c : value.substr(first, last - first + 1))
            {
                if (c == '#')
                    result += "%23";
                else if (c == '\n' || c == '\r')
                    result += ' ';
                else
                    result += c;
            }
            return result;
        }
    }    // namespace

    void host_fingerprint::add(std::string key, std::string const& raw_value,
        bool const compared, bool const compared_at_startup)
    {
        std::string value = normalized_value(raw_value);
        bool const at_startup = compared && compared_at_startup;
        for (fingerprint_entry& e : entries)
        {
            if (e.key == key)
            {
                e.value = HPX_MOVE(value);
                e.compared = compared;
                e.compared_at_startup = at_startup;
                return;
            }
        }
        entries.push_back(fingerprint_entry{
            HPX_MOVE(key), HPX_MOVE(value), compared, at_startup});
    }

    fingerprint_entry const* host_fingerprint::find(
        std::string_view const key) const noexcept
    {
        for (fingerprint_entry const& e : entries)
        {
            if (e.key == key)
                return &e;
        }
        return nullptr;
    }

    host_fingerprint describe_host(threads::topology const& topo)
    {
        machine_description const machine = describe_machine(topo);

        host_fingerprint f;
        // the entries the runtime compares at startup as well
        auto const at_startup = [&f](
                                    char const* key, std::string const& value) {
            f.add(key, value, true, true);
        };
        // a profile is for the hosts of a partition, which differ in name
        f.add("host_name", topo.get_host_name(), false);
        at_startup("cpu_model", topo.get_cpu_model());
        at_startup("architecture", topo.get_architecture());
        at_startup("sockets", std::to_string(machine.sockets));
        at_startup("numa_domains", std::to_string(machine.numa_domains));
        at_startup("cores", std::to_string(machine.cores));
        at_startup("pus", std::to_string(machine.pus));
        at_startup("os_name", topo.get_os_name());
        at_startup("os_release", topo.get_os_release());
        at_startup("os_version", topo.get_os_version());
        at_startup("hpx_version", hpx::full_version_as_string());
        // a rebuild of the same version of HPX keeps the settings valid:
        // the commit and the build type are compared by hpx_tune --check
        // only, not at startup
#if defined(HPX_HAVE_GIT_COMMIT)
        f.add("hpx_commit", HPX_HAVE_GIT_COMMIT);
#else
        f.add("hpx_commit", "");
#endif
        f.add("hpx_build_type", hpx::build_type());
        at_startup("compiler", hpx::boost_compiler());
        at_startup("stdlib", hpx::boost_stdlib());
        return f;
    }

    std::vector<std::string> to_comments(host_fingerprint const& fingerprint)
    {
        std::vector<std::string> comments;
        comments.reserve(fingerprint.entries.size());
        for (fingerprint_entry const& e : fingerprint.entries)
            comments.push_back("fingerprint: " + e.key + " = " + e.value);
        return comments;
    }

    namespace {

        // the value with every '$' that is followed by '{' or '[' doubled,
        // which HPX's ini reader reads as a literal '$'
        std::string escape_expansions(std::string_view const value)
        {
            std::string result;
            result.reserve(value.size());
            for (std::size_t i = 0; i != value.size(); ++i)
            {
                if (value[i] == '$' && i + 1 < value.size() &&
                    (value[i + 1] == '{' || value[i + 1] == '['))
                {
                    result += '$';
                }
                result += value[i];
            }
            return result;
        }
    }    // namespace

    ini_section to_section(host_fingerprint const& fingerprint)
    {
        ini_section section{fingerprint_section, {},
            "every entry is compared with the host at startup, unless its "
            "comment says otherwise"};
        section.settings.reserve(fingerprint.entries.size());
        for (fingerprint_entry const& e : fingerprint.entries)
        {
            // most entries are compared at startup, as the section's comment
            // says, and have no comment of their own; the others say so
            char const* const reason = e.compared_at_startup ? "" :
                e.compared ? "compared with the host by hpx_tune --check only" :
                             "for information, not compared";
            section.settings.push_back(
                tuned_setting{std::string(fingerprint_section) + "." + e.key,
                    escape_expansions(e.value), reason, false});
        }
        return section;
    }

    std::vector<std::string> mismatches(
        host_fingerprint const& profile, host_fingerprint const& here)
    {
        std::vector<std::string> result;
        for (fingerprint_entry const& e : here.entries)
        {
            if (!e.compared)
                continue;
            fingerprint_entry const* const p = profile.find(e.key);
            if (p == nullptr)
            {
                result.push_back(
                    e.key + ": not in the profile, here " + e.value);
            }
            else if (p->value != e.value)
            {
                result.push_back(e.key + ": " + p->value + ", here " + e.value);
            }
        }
        for (fingerprint_entry const& p : profile.entries)
        {
            if (p.compared && here.find(p.key) == nullptr)
                result.push_back(p.key + ": " + p.value + ", not here");
        }
        return result;
    }

    host_fingerprint read_fingerprint(util::section const& config)
    {
        host_fingerprint profile;
        // get_section throws if a section on the way (hpx.tuning) is missing
        if (!config.has_section(fingerprint_section))
            return profile;
        util::section const* const fingerprint =
            config.get_section(fingerprint_section);
        if (fingerprint == nullptr)
            return profile;
        for (auto const& entry : fingerprint->get_entries())
            profile.add(entry.first, fingerprint->get_entry(entry.first));
        return profile;
    }

    std::vector<std::string> mismatches_with_host(
        host_fingerprint const& profile, host_fingerprint const& here)
    {
        host_fingerprint known;
        for (fingerprint_entry const& e : profile.entries)
        {
            if (here.find(e.key) != nullptr)
                known.add(e.key, e.value);
        }
        return mismatches(known, here);
    }

    std::string fingerprint_warning(
        util::section const& config, threads::topology const& topo)
    {
        if (config.get_entry(check_fingerprint_entry, "1") == "0")
            return {};

        host_fingerprint const profile = read_fingerprint(config);
        if (profile.entries.empty())
            return {};

        // this host's entries that are compared at startup
        host_fingerprint here = describe_host(topo);
        for (fingerprint_entry& e : here.entries)
            e.compared = e.compared_at_startup;

        std::vector<std::string> const differences =
            mismatches_with_host(profile, here);
        if (differences.empty())
            return {};

        std::string warning =
            "hpx: warning: the tuned settings in the configuration were "
            "measured on another host or with another version of HPX; they "
            "are used anyway. [hpx.tuning.fingerprint] differs from this "
            "host in:\n";
        for (std::string const& difference : differences)
            warning += "  " + difference + "\n";
        warning += "(" + std::string(check_fingerprint_entry) +
            "=0 turns this check off)\n";
        return warning;
    }

    std::string file_version_warning(util::section const& config)
    {
        std::string const version = config.get_entry(file_version_entry, "");
        if (version.empty())
            return {};

        int read = 0;
        char const* const end = version.data() + version.size();
        auto const [last, error] = std::from_chars(version.data(), end, read);
        if (error != std::errc() || last != end)
        {
            return "hpx: warning: the version of the file of tuned settings "
                   "in the configuration (" +
                std::string(file_version_entry) + " = " + version +
                ") isn't a number; what this HPX doesn't know of the file "
                "is ignored\n";
        }
        if (read <= file_version)
            return {};

        return "hpx: warning: the file of tuned settings in the "
               "configuration has version " +
            version + ", this HPX knows the versions up to " +
            std::to_string(file_version) +
            "; what it doesn't know of the file is ignored\n";
    }
}    // namespace hpx::tuning
