//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file ini_file.hpp
/// \brief Tuned settings as the text of an ini file, section by section.

#pragma once

#include <hpx/config.hpp>
#include <hpx/tuning/tuned_setting.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace hpx::tuning {

    /// The longest comment line to_ini writes, in characters.
    HPX_CXX_CORE_EXPORT inline constexpr std::size_t max_comment_line = 100;

    /// One section of an ini file: its name without the brackets (for
    /// instance "hpx.parcel" or "hpx.idle_tuning.local-priority-fifo.none.20")
    /// and its settings.
    HPX_CXX_CORE_EXPORT struct ini_section
    {
        std::string name;
        std::vector<tuned_setting> settings;
    };

    /// The sections as the text of an ini file: the license header of HPX's
    /// files with the given year (so that a generated file can be added to
    /// the repository as it is), the given comment lines (the host, the
    /// date, the tool's version, ...), then the sections in the given order.
    /// Each setting is preceded by a comment with its reason and, if it
    /// equals HPX's default, says so. HPX's ini reader takes a key without a
    /// dot as one of the section it is in and a key with dots from the root,
    /// so a key is shortened only to a name without a dot: without the
    /// section's name and a dot if it starts with them (in the section
    /// "hpx.parcel.tcp", "hpx.parcel.tcp.enable" is "enable"), else without
    /// a leading "hpx." ("hpx.min_idle_backoff_time" is
    /// "min_idle_backoff_time" in an idle tuning section); any other key is
    /// written in full ("hpx.parcel.bootstrap" in "hpx.parcel.tcp"). Comment
    /// lines are at most max_comment_line characters long, broken at blanks
    /// (HPX's ini reader overflows an HPX thread's stack on lines of a few
    /// hundred characters), and a reason with line breaks is written as one
    /// comment per line; a value is written as it is.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string to_ini(
        std::vector<ini_section> const& sections,
        std::vector<std::string> const& comments, int year);
}    // namespace hpx::tuning
