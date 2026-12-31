//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file record_tuner.hpp
/// \brief Recording what a scheduler counted and what its tuner decided:
///        tuner_recorder, and the tuner part record_tuner built with it
///        (registered as "record").

#pragma once

#include <hpx/config.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <fstream>
#include <memory>
#include <ostream>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads::policies {

    /// Writes what a scheduler counted, and the values of its settings, to a
    /// stream: CSV rows with the time in ms since the recorder was created,
    /// the pool, the worker (a number, or external for the threads from
    /// outside the pool), the counters (see scheduler_counter), the step
    /// counters (see scheduler_step_counter, as <name>_<step>), and the
    /// values of the settings the worker decided with. The stream belongs to
    /// the caller and has to outlive the recorder.
    ///
    /// A record runs in a tuner's update, on a worker of the pool (see
    /// scheduler_tuner::update), so it only formats the rows. They are
    /// written to the stream at most once a second, or once they are
    /// hand_off_size bytes, by a task on the runtime's I/O pool (see
    /// detail::get_default_io_service), or in place if there is none; the
    /// rest when the recorder is destroyed. One write runs at a time, in the
    /// order of the records. Recorders that share a stream have to be kept
    /// from writing at the same time by the caller: their writes can't be
    /// ordered, and even a synchronized stream such as std::cout would
    /// interleave their rows. The "record" part writes to a file of its own.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT tuner_recorder
    {
    public:
        explicit tuner_recorder(
            std::ostream& out, bool totals = false, std::string pool_name = {});

        tuner_recorder(tuner_recorder const&) = delete;
        tuner_recorder(tuner_recorder&&) = delete;
        tuner_recorder& operator=(tuner_recorder const&) = delete;
        tuner_recorder& operator=(tuner_recorder&&) = delete;

        /// Writes the rows not written yet.
        ~tuner_recorder();

        /// The rows are handed off for writing once they are this many
        /// bytes, or a second after the last hand-off.
        static constexpr std::size_t hand_off_size = std::size_t(64) * 1024;

        /// Write one row per worker and one for external: the counts since
        /// the last record, or since the start if totals was given, and the
        /// current values of the settings. The first record writes the
        /// header first.
        void record(scheduler_tuning_counters const& counters,
            scheduler_tuning_parameters const& parameters);

        /// Record once more at the end, when the scheduler is destroyed (see
        /// scheduler_tuner_part::finish), so that the counts since the last
        /// record aren't lost. Nothing if nothing was counted since the last
        /// record; the header and one row if nothing was recorded yet (a run
        /// shorter than the update period). Records only once, later calls do
        /// nothing. The time of the row is the time of this call.
        void finish(scheduler_tuning_counters const& counters,
            scheduler_tuning_parameters const& parameters);

    private:
        void write_header(scheduler_tuning_parameters const& parameters);
        void write_value(scheduler_tuning_parameters const& parameters,
            std::size_t worker, std::size_t id);

        // hand the formatted rows to the writer
        void hand_off();

        // the stream and the rows handed off, shared with the task that
        // writes them on an I/O thread
        struct output;

        // the task on an I/O thread: write what is pending, also what is
        // handed off meanwhile
        static void write_pending(std::shared_ptr<output> const& o);

        bool const totals_;
        std::string const pool_name_;
        std::chrono::steady_clock::time_point const start_;
        // the counters at the last record, and the counts since the start
        // (the counters wrap around, these don't)
        std::vector<std::uint32_t> last_;
        std::vector<std::uint64_t> totals_since_start_;

        std::shared_ptr<output> output_;

        // the rows formatted since the last hand-off, and when that was (ms
        // since start_)
        std::ostringstream rows_;
        std::int64_t last_hand_off_ = 0;

        // finish was called
        bool finished_ = false;
    };

    /// A tuner part that changes no setting and writes what the scheduler
    /// counted, and the settings, after every update of the tuner, once all
    /// parts have decided (see tuner_recorder and
    /// scheduler_tuner_part::after_update). It collects what a learning tuner
    /// would see, to design one from real workloads, and what the other parts
    /// decided. Its period gives the tuner one if no other part has a
    /// shorter one. Registered as "record" (see hpx.scheduler_tuner.record).
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT record_tuner final
      : public scheduler_tuner_part
    {
    public:
        /// Write to out, which has to outlive the part (see tuner_recorder).
        record_tuner(std::ostream& out, std::chrono::milliseconds period,
            bool totals = false, std::string pool_name = {});

        /// Write to a file of its own, opened (and truncated) here. Throws
        /// hpx::exception (bad_parameter) if the file can't be opened.
        record_tuner(std::string const& file_name,
            std::chrono::milliseconds period, bool totals = false,
            std::string pool_name = {});

        ~record_tuner() override;

        [[nodiscard]] std::string_view name() const noexcept override
        {
            return "record";
        }

        [[nodiscard]] std::span<std::string_view const> settings()
            const noexcept override
        {
            return {};
        }

        [[nodiscard]] std::chrono::milliseconds period() const override
        {
            return period_;
        }

        void after_update(scheduler_tuning_counters const& counters,
            scheduler_tuning_parameters const& parameters) override
        {
            recorder_.record(counters, parameters);
        }

        /// The counts since the last update (see tuner_recorder::finish).
        void finish(scheduler_tuning_counters const& counters,
            scheduler_tuning_parameters const& parameters) override
        {
            recorder_.finish(counters, parameters);
        }

    private:
        // the file, if the part writes to one of its own (before recorder_,
        // which writes to it until it is destroyed)
        std::unique_ptr<std::ofstream> file_;
        tuner_recorder recorder_;
        std::chrono::milliseconds const period_;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
