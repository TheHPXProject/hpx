//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file tuning_table.hpp
/// \brief The table of tuned settings by scheduler, tuner and pool size, and
///        its form as an ini file.

#pragma once

#include <hpx/config.hpp>
#include <hpx/tuning/ini_file.hpp>
#include <hpx/tuning/tuned_setting.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

namespace hpx::tuning {

    /// The settings for the pools that use one scheduler and one tuner, of
    /// one size or of any size. A pool takes the row of its scheduler, tuner
    /// and number of workers, else the row of its scheduler and tuner for
    /// any size, else keeps the default settings.
    HPX_CXX_CORE_EXPORT struct tuning_row
    {
        /// the scheduler as --hpx:queuing names it (local-priority-fifo, ...)
        std::string scheduler;
        /// the tuner as hpx.scheduler_tuner names it, empty or "none"
        /// without one
        std::string tuner;
        /// the number of workers of the pool, any_pool_size for a row that
        /// holds for pools of every size
        std::size_t pool_size = 0;
        std::vector<tuned_setting> settings;
    };

    /// The pool size of a row that holds for pools of every size.
    HPX_CXX_CORE_EXPORT inline constexpr std::size_t any_pool_size = 0;

    /// The ini section of a row: hpx.idle_tuning.<scheduler>.<tuner>.<size>,
    /// or hpx.idle_tuning.<scheduler>.<tuner> for any_pool_size, with the
    /// tuner "none" if the row has none.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string section_name(
        tuning_row const& row);

    /// The rows as ini sections, one per row, named by section_name, so
    /// that they can be written into one file with the sections of other
    /// areas (see ini_file.hpp). A setting of the form hpx.<name> (as a row
    /// holds hpx.min_idle_backoff_time) is put under the row's section,
    /// <section>.<name>, where the runtime reads it; other keys stay as they
    /// are.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<ini_section> to_sections(
        std::vector<tuning_row> const& rows);

    /// The table as the text of an ini file: to_ini of ini_file.hpp with
    /// the sections of to_sections. The keys of the idle settings are
    /// written without the leading "hpx.".
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string to_ini(
        std::vector<tuning_row> const& rows,
        std::vector<std::string> const& comments, int year);
}    // namespace hpx::tuning
