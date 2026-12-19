// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/components/process/wait_on_latch.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/process/export_definitions.hpp>

#include <atomic>
#include <memory>
#include <string>

namespace hpx::components::process {

    namespace detail {

        // The launching side of the start of a new locality: the locality
        // that is started with the name given here in
        // HPX_ON_STARTUP_WAIT_ON_LATCH (hpx.on_startup.wait_on_latch) looks
        // the name up at the end of its startup and sends its id to the
        // promise registered under it (see pre_main).
        //
        // An object of this type holds the name for one launch: it registers
        // the promise when it is constructed, which has to happen before the
        // process is started. Otherwise the new locality of a launch whose
        // name turns out to be taken could already run and send its id to
        // the launch that holds the name. Construction throws bad_parameter
        // if the name is taken.
        //
        // The name is unregistered once the id has arrived, before locality()
        // gets it, so that a name can be used again as soon as its launch is
        // over. If the object is destroyed before, and no process that may
        // still connect was started (see keep()), it unregisters the name and
        // completes the promise with an error: nobody will send an id to it,
        // and only completing it frees it (the id it was registered with
        // doesn't keep it alive, the promise does so itself until it has a
        // value).
        //
        // The registration is released exactly once, by whichever of the two
        // comes first (see released_): a name is unregistered only by the
        // launch that registered it, so a launch that has got the name since
        // keeps it.
        class HPX_PROCESS_EXPORT startup_name
        {
        public:
            explicit startup_name(std::string name);
            ~startup_name();

            // (it stands for a registration, which can't be duplicated)
            startup_name(startup_name const&) = delete;
            startup_name(startup_name&&) = delete;
            startup_name& operator=(startup_name const&) = delete;
            startup_name& operator=(startup_name&&) = delete;

            // Called once a process was started that may connect under the
            // name, also after the launch has failed: a launcher that ends
            // before the locality it started has connected (e.g. ssh, which
            // may leave it running) doesn't mean that it won't connect. The
            // name is kept until the id arrives then, also if this object is
            // destroyed before.
            void keep() noexcept
            {
                keep_ = true;
            }

            // the name the locality sends its id to
            std::string const& name() const noexcept
            {
                return name_;
            }

            // Becomes ready with the id of the new locality as soon as it has
            // sent it, before the name is unregistered: whether the locality
            // has reported its startup (a locality may exit right after
            // that, before the name is unregistered).
            hpx::shared_future<hpx::id_type> const& reported() const noexcept
            {
                return reported_;
            }

            // becomes ready with the id of the new locality once the name has
            // been unregistered
            hpx::shared_future<hpx::id_type> const& locality() const noexcept
            {
                return locality_;
            }

        private:
            std::string name_;

            // the promise the new locality sends its id to, registered under
            // the name
            hpx::distributed::promise<hpx::id_type> startup_;

            // Set by whoever releases the registration (unregisters the
            // name): the continuation that has received the id, or the
            // destructor. Shared with the continuation, which may run after
            // this object is gone.
            std::shared_ptr<std::atomic<bool>> released_;

            // the future of the promise, and the continuation that
            // unregisters the name once the id has arrived
            hpx::shared_future<hpx::id_type> reported_;
            hpx::shared_future<hpx::id_type> locality_;

            bool keep_ = false;
        };

        // An initializer of the launcher that starts a new locality on
        // another host (see launch_connecting_locality with on_host): once
        // the launcher runs, the name is kept until the id arrives (see
        // startup_name::keep). The locality may connect even if the launch
        // fails after that, for instance because a later initializer throws
        // from its on_fork_success: the executor ends the launcher then, but
        // that doesn't always end the program on the other host. A launcher
        // that couldn't be started never runs a program, so the name is
        // released then, as usual. The executor calls on_fork_success in the
        // order of the initializers, so this one comes after throw_on_error
        // (which fails the launch there if the launcher couldn't be run: on
        // POSIX on_fork_success runs also if execve has failed), and before
        // the caller's initializers.
        //
        // The name isn't sent: the launcher always runs on this locality (it
        // is started with hpx::find_here()), and the copies of this
        // initializer share it.
        class keep_startup_name
#if defined(HPX_WINDOWS)
          : public hpx::process::windows::initializers::initializer_base
#else
          : public hpx::process::posix::initializers::initializer_base
#endif
        {
        public:
            // for serialization only
            keep_startup_name() = default;

            explicit keep_startup_name(
                std::shared_ptr<startup_name> startup) noexcept
              : startup_(HPX_MOVE(startup))
            {
            }

#if defined(HPX_WINDOWS)
            template <typename WindowsExecutor>
            void on_CreateProcess_success(WindowsExecutor&) const noexcept
#else
            template <typename PosixExecutor>
            void on_fork_success(PosixExecutor&) const noexcept
#endif
            {
                if (startup_)
                {
                    startup_->keep();
                }
            }

        private:
            friend class hpx::serialization::access;

            // (nothing is sent, see above)
            template <typename Archive>
            void serialize(Archive&, unsigned)
            {
            }

            std::shared_ptr<startup_name> startup_;
        };
    }    // namespace detail

    /// An initializer of \a hpx::components::process::execute that waits,
    /// after the child process is started, until the HPX locality it runs
    /// has started and connected to this application, and that keeps the id
    /// of that locality.
    ///
    /// The child has to know the name given here: it is passed to it in the
    /// environment variable `HPX_ON_STARTUP_WAIT_ON_LATCH` (the configuration
    /// entry `hpx.on_startup.wait_on_latch`). At the end of its startup the
    /// new locality sends its id (\a hpx::find_here()) to a promise that is
    /// registered with AGAS under that name, which is unregistered then.
    /// \a hpx::components::process::child::locality() of the child process
    /// is a future of the id, which is known once the child was returned
    /// (the future becomes ready once the child component has answered).
    /// (The names come from the latch that was used before the id was sent.)
    ///
    /// It needs the distributed runtime, so it is part of this component,
    /// not of hpx::process.
    class wait_on_latch
#if defined(HPX_WINDOWS)
      : public hpx::process::windows::initializers::initializer_base
#else
      : public hpx::process::posix::initializers::initializer_base
#endif
    {
    public:
        /// Constructs an initializer without a name, for serialization only.
        wait_on_latch() = default;

        /// \param connect_to The name the new locality looks for, the one
        ///                   given to it in `HPX_ON_STARTUP_WAIT_ON_LATCH`.
        explicit wait_on_latch(std::string const& connect_to)
          : connect_to_(connect_to)
        {
        }

        /// Called by the executor before the child process is started:
        /// registers the name the new locality sends its id to.
        ///
        /// \throws hpx::exception with \a hpx::error::bad_parameter if
        ///         another launch waits for a locality under that name: the
        ///         process isn't started then.
#if defined(HPX_WINDOWS)
        template <typename WindowsExecutor>
        void on_CreateProcess_setup(WindowsExecutor&) const
#else
        template <typename PosixExecutor>
        void on_fork_setup(PosixExecutor&) const
#endif
        {
            // Registered before the process starts, so that a locality never
            // runs whose launch couldn't get the name (it could send its id
            // to the launch that has it). The name is released again when the
            // last copy of this initializer goes away, if the process didn't
            // start or the id didn't arrive, and when the launch fails (see
            // on_launch_error).
            //
            // A name held from an earlier launch with this initializer that
            // failed before its process was started is released first, so
            // that the launch can be tried again. (It is released only if no
            // copy of this initializer holds it as well: an initializer is
            // meant for one launch at a time.)
            startup_.reset();

            // The id of an earlier launch with this initializer isn't the one
            // of this launch: if this one fails, locality() is invalid.
            locality_ = hpx::invalid_id;

            startup_ = std::make_shared<detail::startup_name>(connect_to_);
        }

        /// Called by the executor once the child process runs: waits until
        /// the new locality has connected and sent its id, and keeps the id.
#if defined(HPX_WINDOWS)
        template <typename WindowsExecutor>
        void on_CreateProcess_success(WindowsExecutor&) const
#else
        template <typename PosixExecutor>
        void on_fork_success(PosixExecutor&) const
#endif
        {
            // The process runs: it may still connect if waiting for it fails,
            // so the name is kept until its id arrives (see
            // startup_name::keep). (If an initializer before this one throws
            // from its on_fork_success, this isn't called: the executor ends
            // the process then, which won't connect anymore.)
            startup_->keep();

            // Wait for the newly launched HPX locality to connect back here
            // and to send its id.
            locality_ = startup_->locality().get();
        }

        /// Called by the executor if the launch has failed: releases the
        /// name, so that another launch can use it right away, also with
        /// another initializer, while the caller still holds this one.
#if defined(HPX_WINDOWS)
        template <typename WindowsExecutor>
        void on_launch_error(WindowsExecutor&) const noexcept
#else
        template <typename PosixExecutor>
        void on_launch_error(PosixExecutor&) const noexcept
#endif
        {
            // (the destructor of startup_name releases the name if this was
            // the last copy holding it; it doesn't throw)
            startup_.reset();
        }

        /// The id of the locality that was started, \a hpx::invalid_id
        /// before it has connected.
        hpx::id_type const& locality() const noexcept
        {
            return locality_;
        }

    private:
        friend class hpx::serialization::access;

        // sends the initializer to where the child process is started
        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // (only the name is sent, the id is known once the child has
            // been started where this is used)
            // clang-format off
            ar & connect_to_;
            // clang-format on
        }

        // the name the new locality sends its id to, the one given to it in
        // HPX_ON_STARTUP_WAIT_ON_LATCH
        std::string connect_to_;

        // The name, held from before the process starts until the id has
        // arrived (set by on_fork_setup, on_CreateProcess_setup on Windows).
        // It is shared by the copies of the initializer, and isn't sent.
        mutable std::shared_ptr<detail::startup_name> startup_;

        // set by on_fork_success (on_CreateProcess_success on Windows), which
        // the executor calls on the initializer as it was given, possibly as
        // a const object
        mutable hpx::id_type locality_;
    };
}    // namespace hpx::components::process
