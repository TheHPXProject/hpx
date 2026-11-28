//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/threading_base/detail/get_default_io_service.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>
#include <hpx/threading_base/tuners/recording_tuner.hpp>

#include <asio/io_context.hpp>
#include <asio/post.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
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

        output_->out << output_->pending << rows_.str();
        output_->out.flush();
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

        o->writing = true;
        while (!o->closed && !o->pending.empty())
        {
            std::string data;
            data.swap(o->pending);

            l.unlock();
            o->out << data;
            o->out.flush();
            l.lock();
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
        if (io == nullptr)
        {
            // no I/O pool: write here, after a write in progress
            output_->cond.wait(l, [this] { return !output_->writing; });
            output_->out << output_->pending << rows;
            output_->out.flush();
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
            last_.assign(
                (num_workers + 1) * scheduler_tuning_counters::size, 0);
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

            std::size_t const first = w * scheduler_tuning_counters::size;
            for (std::size_t i = 0; i != scheduler_tuning_counters::size; ++i)
            {
                // the difference is right also if the counter wrapped around
                std::uint32_t const value =
                    counters.get(worker, static_cast<scheduler_counter>(i));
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

        // hand the rows off now and then, the update doesn't write
        if (static_cast<std::size_t>(rows_.tellp()) >= hand_off_size ||
            ms - last_hand_off_ >= 1000)
        {
            last_hand_off_ = ms;
            hand_off();
        }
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
        for (std::size_t id = 0; id != parameters.size(); ++id)
        {
            rows_ << ',';
            write_csv_field(rows_, parameters.info(id).name);
        }
        rows_ << '\n';
    }

    ///////////////////////////////////////////////////////////////////////////
    recording_file::recording_file(std::string const& file_name)
      : file_(file_name, std::ios::out | std::ios::trunc)
    {
        // fail when the scheduler is created rather than on the first update
        if (!file_)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "recording_file",
                "can't open {} (see hpx.scheduler_tuner.file and "
                "hpx.scheduler_tuner.record)",
                file_name);
        }
    }
}    // namespace hpx::threads::policies
