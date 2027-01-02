//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file host_fingerprint.hpp
/// \brief What a set of tuned settings was measured on: the host, its
///        operating system and the build of HPX, so that a profile used on
///        another machine can be recognized.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/tuning/ini_file.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <string_view>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::tuning {

    /// One item of a fingerprint. Keys are single words with underscores
    /// ("cpu_model", "hpx_commit"), as a dot would read as a further section
    /// level in an ini file; the entries of an area start with its name
    /// ("parcel_conduits").
    HPX_CXX_CORE_EXPORT struct fingerprint_entry
    {
        std::string key;
        std::string value;
        /// whether a different value on another host is a mismatch (false
        /// for what differs between the hosts a profile is for, such as the
        /// host's name)
        bool compared = true;
        /// whether the runtime compares it at startup too: true for the core
        /// entries of describe_host, which the runtime can describe, except
        /// the commit and the build type of HPX (a rebuild of the same
        /// version keeps the tuned settings valid); false for an area's
        /// entries, which only hpx_tune --check compares
        bool compared_at_startup = false;
        /// whether a host that has the entry and a profile that lacks it
        /// differ (false for what depends on what a process loaded, such as
        /// a library's version: compared only where both have it)
        bool required = true;
    };

    /// The fingerprint of a host: an ordered list of entries with unique
    /// keys, to which each tuning area appends its own.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT host_fingerprint
    {
        std::vector<fingerprint_entry> entries;

        /// Append an entry, or replace the value of the entry with the same
        /// key, keeping its place. The value is stored as HPX's ini reader
        /// reads it back from the written section, so that a profile and
        /// this host compare equal: without leading and trailing white
        /// space, with every '#' (where the reader's comments start)
        /// written as "%23" (an operating system's version can have one:
        /// "#1 SMP PREEMPT_DYNAMIC ..."), and with a line break inside it
        /// written as a blank (the reader reads a value to the end of its
        /// line). An entry that isn't compared isn't compared at startup
        /// either; an area's entries keep the default, as the runtime
        /// compares only the core entries.
        void add(std::string key, std::string const& value,
            bool compared = true, bool compared_at_startup = false);

        /// The entry with the given key, nullptr if there is none.
        [[nodiscard]] fingerprint_entry const* find(
            std::string_view key) const noexcept;
    };

    /// The section of the ini file that holds the fingerprint.
    HPX_CXX_CORE_EXPORT inline constexpr char const* fingerprint_section =
        "hpx.tuning.fingerprint";

    /// The core part of the fingerprint of this host, from the topology and
    /// HPX's version: host_name (not compared), cpu_model, architecture,
    /// sockets, numa_domains, cores, pus, os_name, os_release, os_version,
    /// hpx_version, hpx_commit and hpx_build_type (both compared by
    /// hpx_tune --check only), compiler (its name and major and minor
    /// version), compiler_full (its full version, compared by hpx_tune
    /// --check only), stdlib, and library_<name> for each library whose
    /// version the process has registered (hpx::config_registry, the
    /// loaded library's version; HPX itself is hpx_version), compared
    /// only where the profile has it too. Values that aren't known are
    /// empty.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT host_fingerprint describe_host(
        threads::topology const& topo);

    /// The fingerprint as comment lines of an ini file, one per entry
    /// ("fingerprint: cpu_model = ...").
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string> to_comments(
        host_fingerprint const& fingerprint);

    /// The fingerprint as an ini section, [hpx.tuning.fingerprint], one key
    /// per entry, so that the runtime can read it back. A '$' that is
    /// followed by '{' or '[' is written doubled, so that HPX's ini reader
    /// takes it literally instead of expanding it.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT ini_section to_section(
        host_fingerprint const& fingerprint);

    /// The entries in which a profile's fingerprint and this host's differ,
    /// one line each ("cpu_model: <profile's value>, here <this host's>"):
    /// the compared entries of this host whose value differs or that the
    /// profile lacks (if they are required), and the compared entries of
    /// the profile that this host lacks. Empty if they agree.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string> mismatches(
        host_fingerprint const& profile, host_fingerprint const& here);

    /// The fingerprint in the [hpx.tuning.fingerprint] section of a
    /// configuration (a file of tuned settings as HPX's ini reader reads
    /// it); empty if it has none. Whether an entry is compared is written as
    /// a comment only, so every entry read counts as compared.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT host_fingerprint read_fingerprint(
        util::section const& config);

    /// The mismatches (as mismatches()) of the entries of a profile that
    /// this host has: the profile's entries this host lacks, such as an
    /// area's, which only that area can describe, aren't compared.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string>
    mismatches_with_host(
        host_fingerprint const& profile, host_fingerprint const& here);

    /// The configuration entry that turns the runtime's check of the
    /// fingerprint off when it is 0 (it is on by default).
    HPX_CXX_CORE_EXPORT inline constexpr char const* check_fingerprint_entry =
        "hpx.tuning.check_fingerprint";

    /// The warning the runtime prints at startup (on locality 0, once for
    /// the application) if its configuration has a
    /// fingerprint ([hpx.tuning.fingerprint], from a file of tuned settings)
    /// that differs from this host's (describe_host) in an entry compared at
    /// startup: a first line, then one line per mismatch
    /// (mismatches_with_host). The
    /// settings are used anyway. Empty if the configuration has no
    /// fingerprint, if it agrees with this host, or if
    /// hpx.tuning.check_fingerprint is 0.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string fingerprint_warning(
        util::section const& config, threads::topology const& topo);

    /// The warning the runtime prints at startup (on locality 0, once for
    /// the application) if its configuration has a file of tuned settings
    /// of another version (hpx.tuning.file_version) than this HPX writes and
    /// reads (file_version), or one whose version isn't a number: what this
    /// HPX doesn't know of a newer file is ignored, and settings that moved
    /// since an older file was written aren't read. Empty if the
    /// configuration has no version (no file of tuned settings, or one
    /// written before files had a version) or this HPX's.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string file_version_warning(
        util::section const& config);
}    // namespace hpx::tuning

#include <hpx/config/warnings_suffix.hpp>
