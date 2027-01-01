//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/config_registry.hpp>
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

    namespace {

        // the compiler's name with its major and minor version, which the
        // runtime compares at startup (a patch release keeps the settings)
        std::string compiler_name_and_version()
        {
#if defined(__clang__)
#if defined(__apple_build_version__)
            std::string const name = "Apple Clang ";
#else
            std::string const name = "Clang ";
#endif
            return name + std::to_string(__clang_major__) + "." +
                std::to_string(__clang_minor__);
#elif defined(__GNUC__)
            return "GNU C++ " + std::to_string(__GNUC__) + "." +
                std::to_string(__GNUC_MINOR__);
#elif defined(_MSC_VER)
            return "Microsoft Visual C++ " + std::to_string(_MSC_VER / 100) +
                "." + std::to_string(_MSC_VER % 100);
#else
            return hpx::boost_compiler();
#endif
        }

        // the compiler's full version, which hpx_tune --check compares;
        // for MSVC with its build number, which hpx::boost_compiler()
        // leaves out (19.44.35207.1, not 1944)
        std::string compiler_full_version()
        {
#if defined(_MSC_FULL_VER) && !defined(__clang__)
            return "Microsoft Visual C++ " +
                std::to_string(_MSC_FULL_VER / 10000000) + "." +
                std::to_string((_MSC_FULL_VER / 100000) % 100) + "." +
                std::to_string(_MSC_FULL_VER % 100000) + "." +
                std::to_string(_MSC_BUILD);
#else
            return hpx::boost_compiler();
#endif
        }

        // The release of the operating system. hwloc gives Windows' kernel
        // version, 10 for Windows 10 and Windows 11 alike (both are NT
        // 10.0): Windows 11 is build 22000 and later, the third field of the
        // version ("10.0.26300").
        std::string os_release(threads::topology const& topo)
        {
            std::string release = topo.get_os_release();
#if defined(HPX_WINDOWS)
            if (release == "10")
            {
                std::string const version = topo.get_os_version();
                std::size_t const first = version.find('.');
                std::size_t const second = first == std::string::npos ?
                    std::string::npos :
                    version.find('.', first + 1);
                if (second != std::string::npos)
                {
                    char const* const begin = version.data() + second + 1;
                    char const* const end = version.data() + version.size();
                    unsigned long build = 0;
                    auto const [ptr, ec] = std::from_chars(begin, end, build);
                    if (ec == std::errc() && ptr != begin && build >= 22000)
                        release = "11";
                }
            }
#endif
            return release;
        }

        // "library_" and the library's name in lower case, with every
        // character but a letter or a digit written as '_', so that the key
        // is a single word ("Open MPI": "library_open_mpi")
        std::string library_key(std::string_view const name)
        {
            std::string key = "library_";
            for (char const c : name)
            {
                if (c >= 'A' && c <= 'Z')
                    key += static_cast<char>(c - 'A' + 'a');
                else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                    key += c;
                else
                    key += '_';
            }
            return key;
        }
    }    // namespace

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
        at_startup("os_release", os_release(topo));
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
        // the compiler's minor version at startup, its full version by
        // hpx_tune --check only
        at_startup("compiler", compiler_name_and_version());
        f.add("compiler_full", compiler_full_version());
        at_startup("stdlib", hpx::boost_stdlib());

        // the versions of the libraries the process has registered, each
        // compared only where the profile has it too, as what a process
        // registers depends on what it loaded; complete_version() registers
        // the built-in ones (Boost, Hwloc) first
        [[maybe_unused]] std::string const versions = hpx::complete_version();
        for (config_registry::library_version const& library :
            config_registry::get_library_versions())
        {
            // HPX itself is hpx_version
            if (library.version == nullptr || library.name == "HPX")
                continue;
            std::string const key = library_key(library.name);
            at_startup(key.c_str(), library.version());
            for (fingerprint_entry& e : f.entries)
            {
                if (e.key == key)
                    e.required = false;
            }
        }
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
            std::string reason;
            if (!e.compared)
                reason = "for information, not compared";
            else if (!e.compared_at_startup)
                reason = "compared with the host by hpx_tune --check only";
            if (e.compared && !e.required)
            {
                reason += reason.empty() ? "compared only " : ", ";
                reason += "where the host has it too";
            }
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
                // compared only where the profile has it too
                if (!e.required)
                    continue;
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
        if (read == file_version)
            return {};
        if (read < file_version)
        {
            return "hpx: warning: the file of tuned settings in the "
                   "configuration has version " +
                version + ", older than this HPX's " +
                std::to_string(file_version) +
                "; settings that moved since aren't read, write the file "
                "again with hpx_tune\n";
        }

        return "hpx: warning: the file of tuned settings in the "
               "configuration has version " +
            version + ", this HPX knows the versions up to " +
            std::to_string(file_version) +
            "; what it doesn't know of the file is ignored\n";
    }
}    // namespace hpx::tuning
