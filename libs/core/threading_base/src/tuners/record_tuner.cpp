//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/threading_base/detail/get_default_io_service.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>
#include <hpx/threading_base/tuners/record_tuner.hpp>

#include <asio/io_context.hpp>
#include <asio/post.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <ios>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hpx::threads::policies {

    namespace {

        // A field of a CSV row: as it is, or in double quotes (with its
        // double quotes doubled) if it contains a comma, a double quote or a
        // line break, for instance a pool name of an application.
        void write_csv_field(std::ostream& out, std::string_view const field)
        {
            if (field.find_first_of(",\"\r\n") == std::string_view::npos)
            {
                out << field;
                return;
            }
            out << '"';
            for (char const c : field)
            {
                if (c == '"')
                    out << '"';
                out << c;
            }
            out << '"';
        }

        // Writes data to the stream of a recorder. A stream may throw (an
        // application's stream with exceptions enabled, or its streambuf):
        // the failure is logged, and false tells the caller to write nothing
        // more to it.
        [[nodiscard]] bool write_out(
            std::ostream& out, std::string const& data) noexcept
        {
            try
            {
                out << data;
                out.flush();
                return true;
            }
            catch (...)
            {
                // the logging allocates, and may throw too
                try
                {
                    LTM_(error).format("record_tuner: writing the rows "
                                       "failed, no more rows are written: {}",
                        hpx::get_error_what(std::current_exception()));
                }
                catch (...)    // NOLINT(bugprone-empty-catch)
                {
                }
                return false;
            }
        }

        // The columns of a row: the counters, then each step counter for
        // each step of the backoff.
        constexpr std::size_t counter_columns =
            scheduler_tuning_counters::size +
            scheduler_tuning_counters::step_counters *
                scheduler_tuning_counters::steps;

        // the value of the given column for the given worker
        std::uint32_t column_value(scheduler_tuning_counters const& counters,
            std::size_t const worker, std::size_t const column) noexcept
        {
            if (column < scheduler_tuning_counters::size)
            {
                return counters.get(
                    worker, static_cast<scheduler_counter>(column));
            }
            std::size_t const i = column - scheduler_tuning_counters::size;
            return counters.get_step(worker,
                static_cast<scheduler_step_counter>(
                    i / scheduler_tuning_counters::steps),
                i % scheduler_tuning_counters::steps);
        }
    }    // namespace

    struct tuner_recorder::output
    {
        explicit output(std::ostream& out) noexcept
          : out(out)
        {
        }

        std::ostream& out;

        std::mutex mtx;
        std::condition_variable cond;

        // handed off, not written yet
        std::string pending;

        // a write task is posted and hasn't started, or a task writes
        bool posted = false;
        bool writing = false;

        // the recorder is gone: a task that starts late does nothing
        bool closed = false;

        // a write failed: nothing more is written
        bool failed = false;
    };

    tuner_recorder::tuner_recorder(
        std::ostream& out, bool const totals, std::string pool_name)
      : totals_(totals)
      , pool_name_(HPX_MOVE(pool_name))
      , start_(std::chrono::steady_clock::now())
      , output_(std::make_shared<output>(out))
    {
    }

    tuner_recorder::~tuner_recorder()
    {
        // wait for a write in progress (a task posted but not started is
        // left alone: the I/O pool may not run it anymore), then write the
        // rest here
        std::unique_lock<std::mutex> l(output_->mtx);
        output_->cond.wait(l, [this] { return !output_->writing; });
        output_->closed = true;

        if (!output_->failed)
        {
            try
            {
                output_->pending += rows_.str();
            }
            catch (...)    // NOLINT(bugprone-empty-catch)
            {
                // out of memory: the rows of the last period are lost, the
                // earlier ones are still written
            }
            output_->failed = !write_out(output_->out, output_->pending);
        }
        output_->pending.clear();
    }

    void tuner_recorder::write_pending(std::shared_ptr<output> const& o)
    {
        std::unique_lock<std::mutex> l(o->mtx);
        o->posted = false;
        if (o->closed)
        {
            return;
        }

        // write_out doesn't throw, so the waiters are always notified
        o->writing = true;
        while (!o->closed && !o->failed && !o->pending.empty())
        {
            std::string data;
            data.swap(o->pending);

            l.unlock();
            bool const written = write_out(o->out, data);
            l.lock();
            if (!written)
            {
                o->failed = true;
                o->pending.clear();
            }
        }
        o->writing = false;
        o->cond.notify_all();
    }

    void tuner_recorder::hand_off()
    {
        std::string rows = HPX_MOVE(rows_).str();
        rows_.str(std::string());
        rows_.clear();
        if (rows.empty())
        {
            return;
        }

        ::asio::io_context* io = threads::detail::get_default_io_service();

        std::unique_lock<std::mutex> l(output_->mtx);
        if (output_->failed)
        {
            return;    // a write failed, the rows are dropped
        }
        if (io == nullptr)
        {
            // no I/O pool: write here, after a write in progress
            output_->cond.wait(l, [this] { return !output_->writing; });
            if (!output_->failed)
            {
                output_->pending += rows;
                output_->failed = !write_out(output_->out, output_->pending);
            }
            output_->pending.clear();
            return;
        }

        output_->pending += rows;
        if (output_->posted || output_->writing)
        {
            return;    // the task in flight writes these too
        }
        output_->posted = true;
        l.unlock();

        ::asio::post(*io, [o = output_] { write_pending(o); });
    }

    void tuner_recorder::record(scheduler_tuning_counters const& counters,
        scheduler_tuning_parameters const& parameters)
    {
        std::size_t const num_workers = counters.num_workers();
        if (last_.empty())
        {
            write_header(parameters);
            // the earlier counts, per worker and for external
            last_.assign((num_workers + 1) * counter_columns, 0);
            totals_since_start_.assign(last_.size(), 0);
        }

        auto const ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start_)
                            .count();

        for (std::size_t w = 0; w <= num_workers; ++w)
        {
            bool const external = w == num_workers;
            std::size_t const worker =
                external ? scheduler_tuning_counters::external : w;

            rows_ << ms << ',';
            write_csv_field(rows_, pool_name_);
            rows_ << ',';
            if (external)
                rows_ << "external";
            else
                rows_ << w;

            std::size_t const first = w * counter_columns;
            for (std::size_t i = 0; i != counter_columns; ++i)
            {
                // the difference is right also if the counter wrapped around
                std::uint32_t const value = column_value(counters, worker, i);
                std::uint32_t const delta = value - last_[first + i];
                last_[first + i] = value;
                totals_since_start_[first + i] += delta;

                rows_ << ',';
                if (totals_)
                    rows_ << totals_since_start_[first + i];
                else
                    rows_ << delta;
            }

            // the settings this worker decided with (none for the threads
            // from outside the pool)
            for (std::size_t id = 0; id != parameters.size(); ++id)
            {
                rows_ << ',';
                if (!external)
                {
                    write_value(parameters, w, id);
                }
            }
            rows_ << '\n';
        }

        // hand the rows off now and then, the update doesn't write (not
        // once finished: the destructor writes the rest in place)
        if (!finished_ &&
            (static_cast<std::size_t>(rows_.tellp()) >= hand_off_size ||
                ms - last_hand_off_ >= 1000))
        {
            last_hand_off_ = ms;
            hand_off();
        }
    }

    void tuner_recorder::finish(scheduler_tuning_counters const& counters,
        scheduler_tuning_parameters const& parameters)
    {
        if (finished_)
        {
            return;
        }
        finished_ = true;

        // nothing counted since the last record: no row, nothing is lost
        if (!last_.empty())
        {
            bool changed = false;
            std::size_t const num_workers = counters.num_workers();
            for (std::size_t w = 0; w <= num_workers && !changed; ++w)
            {
                std::size_t const worker =
                    w == num_workers ? scheduler_tuning_counters::external : w;
                std::size_t const first = w * counter_columns;
                for (std::size_t i = 0; i != counter_columns; ++i)
                {
                    if (column_value(counters, worker, i) != last_[first + i])
                    {
                        changed = true;
                        break;
                    }
                }
            }
            if (!changed)
            {
                return;
            }
        }

        // the rows stay with the recorder (see record): its destructor
        // writes them in place, the I/O pool may not run anymore
        record(counters, parameters);
    }

    void tuner_recorder::write_value(
        scheduler_tuning_parameters const& parameters, std::size_t const worker,
        std::size_t const id)
    {
        // each setting as its type; a setting for the whole pool has the same
        // value for every worker
        if (parameters.info(id).type == tuning_parameter_type::real)
        {
            rows_ << parameters.get<float>(worker, id);
        }
        else
        {
            rows_ << parameters.get<std::uint32_t>(worker, id);
        }
    }

    void tuner_recorder::write_header(
        scheduler_tuning_parameters const& parameters)
    {
        rows_ << "ms,pool,worker";
        for (std::size_t i = 0; i != scheduler_tuning_counters::size; ++i)
        {
            rows_ << ','
                  << get_scheduler_counter_name(
                         static_cast<scheduler_counter>(i));
        }
        // the step counters, as <name>_<step> (the last step also counts
        // the later ones)
        for (std::size_t c = 0; c != scheduler_tuning_counters::step_counters;
            ++c)
        {
            char const* name = get_scheduler_step_counter_name(
                static_cast<scheduler_step_counter>(c));
            for (std::size_t step = 0; step != scheduler_tuning_counters::steps;
                ++step)
            {
                rows_ << ',' << name << '_' << step;
            }
        }
        for (std::size_t id = 0; id != parameters.size(); ++id)
        {
            rows_ << ',';
            write_csv_field(rows_, parameters.info(id).name);
        }
        rows_ << '\n';
    }

    ///////////////////////////////////////////////////////////////////////////
    namespace {

        std::unique_ptr<std::ofstream> open_record_file(
            std::string const& file_name)
        {
            auto file = std::make_unique<std::ofstream>(
                file_name, std::ios::out | std::ios::trunc);

            // fail when the scheduler is created rather than on the first
            // update
            if (!*file)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "record_tuner",
                    "can't open {} (see hpx.scheduler_tuner.record)",
                    file_name);
            }
            return file;
        }
    }    // namespace

    record_tuner::record_tuner(std::ostream& out,
        std::chrono::milliseconds const period, bool const totals,
        std::string pool_name)
      : recorder_(out, totals, HPX_MOVE(pool_name))
      , period_(period)
    {
    }

    record_tuner::record_tuner(std::string const& file_name,
        std::chrono::milliseconds const period, bool const totals,
        std::string pool_name)
      : file_(open_record_file(file_name))
      , recorder_(*file_, totals, HPX_MOVE(pool_name))
      , period_(period)
    {
    }

    record_tuner::~record_tuner() = default;
}    // namespace hpx::threads::policies
