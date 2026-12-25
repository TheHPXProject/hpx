// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_components.hpp>

#include <hpx/modules/process_local.hpp>

#include <hpx/components/process/child.hpp>
#include <hpx/components/process/redirect_streams.hpp>
#include <hpx/components/process/wait_on_latch.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace hpx::components::process {

    // the initializers of hpx::process::execute (run_exe, set_args, ...),
    // used with execute below as process::run_exe and so on
    using namespace hpx::process::initializers;

    ///////////////////////////////////////////////////////////////////////////
    template <typename... Ts>
    child execute(hpx::id_type const& id, Ts&&... ts)
    {
        return hpx::new_<child>(id, HPX_FORWARD(Ts, ts)...);
    }

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Launch an executable as a new HPX locality that connects to the
    ///        currently running (bootstrap) locality via TCP.
    ///
    /// This function spawns \p to_launch as a child process configured to join
    /// the calling HPX runtime as an additional, connecting locality. It forces
    /// the TCP parcelport for bootstrapping, forwards AGAS server address/port
    /// information from the current runtime's configuration, lets the operating
    /// system pick an ephemeral parcel port for the new locality, and blocks
    /// the caller until the spawned locality has finished starting up: it then
    /// sends its id to a promise registered with AGAS under a name derived
    /// from the executable name and, optionally, \p spawn_id (see
    /// \a wait_on_latch). The name is registered before the process is
    /// started and unregistered once the id has arrived (or once the launch
    /// has failed). The id is known once this has returned:
    /// \a child::locality() of the returned object asks the child component
    /// for it, which doesn't wait for the locality, but the future it returns
    /// becomes ready only once that component has answered.
    ///
    /// \param to_launch  Path to the executable to launch as the connecting
    ///                    locality.
    /// \param outer_args Additional command-line arguments appended after the
    ///                    mandatory HPX bootstrap arguments
    ///                    (`--hpx:ignore-batch-env`,
    ///                    `--hpx:ini=hpx.parcel.tcp.priority=1000`,
    ///                    `--hpx:ini=hpx.parcel.bootstrap=tcp`). Defaults to an
    ///                    empty list. The new locality is given an explicit
    ///                    name with `--hpx:ini=hpx.locality_name=<name>` (see
    ///                    \a hpx::find_locality): it is registered before this
    ///                    returns, and if it is taken the locality doesn't
    ///                    start.
    /// \param outer_env  Additional environment variable entries in
    ///                    `"NAME=value"` form (or just `"NAME"` to set an empty
    ///                    value) that are merged into (and override) the
    ///                    inherited environment before launching the child
    ///                    process. Defaults to an empty list.
    /// \param spawn_id   Optional identifier used to disambiguate the startup
    ///                    name when multiple instances of the same executable
    ///                    are launched concurrently. When present, the name
    ///                    is `"<exe-stem>/<spawn_id>"`; otherwise it is
    ///                    `"<exe-stem>/<locality>/<n>"` with the id of this
    ///                    locality and a number \c n that is unique in this
    ///                    process, which never collides with an explicit
    ///                    spawn_id or the name chosen by another locality.
    ///
    /// \returns A \c child object representing the launched connecting-locality
    ///          process, once it has signaled startup completion. The id of
    ///          the new locality is known then: \a child::locality() is a
    ///          future of it, which becomes ready once the child component
    ///          has answered (\c locality(hpx::launch::sync) is the id).
    ///
    /// \throws hpx::exception (or a derived type) if the child process could
    ///         not be started (\c process::throw_on_error() is used), and
    ///         with \a hpx::error::bad_parameter, without starting it, if
    ///         another launch waits for a locality under the same name (the
    ///         same \p spawn_id), or if \p outer_args set
    ///         `hpx.on_startup.wait_on_latch` (the name under which the new
    ///         locality reports its id belongs to the launch). Throws
    ///         \a hpx::error::network_error if the process ends before the
    ///         new locality has connected (e.g. as its startup fails),
    ///         instead of waiting for it forever.
    ///
    /// \note The following environment variables are set (overriding any
    ///       inherited values) before launching:
    ///       - `HPX_AGAS_SERVER_ADDRESS` / `HPX_AGAS_SERVER_PORT` ? taken from
    ///         the current runtime's `hpx.agas.address` / `hpx.agas.port`
    ///         configuration entries.
    ///       - `HPX_PARCEL_SERVER_ADDRESS` ? same address as the AGAS server.
    ///       - `HPX_PARCEL_SERVER_PORT` ? set to `"0"` so the OS assigns an
    ///         ephemeral port.
    ///       - `HPX_ON_STARTUP_WAIT_ON_LATCH` ? the startup name described
    ///         above, under which the new locality finds the promise it sends
    ///         its id to (the name of the variable stems from the latch that
    ///         was used before the id was sent).
    HPX_PROCESS_EXPORT child launch_connecting_locality(
        std::string const& to_launch,
        std::vector<std::string> const& outer_args = {},
        std::vector<std::string> const& outer_env = {},
        std::optional<std::uint64_t> spawn_id = nullopt);

    namespace detail {

        // what launch_connecting_locality starts: the executable, the
        // directory it runs in, its arguments and environment, and the name
        // under which it reports its startup (see wait_on_latch)
        struct connecting_locality_launch
        {
            std::string executable;
            std::string directory;
            std::vector<std::string> args;
            std::vector<std::string> env;
            std::string latch;
        };

        HPX_PROCESS_EXPORT connecting_locality_launch
        prepare_connecting_locality(std::string const& to_launch,
            std::vector<std::string> const& outer_args,
            std::vector<std::string> const& outer_env,
            std::optional<std::uint64_t> spawn_id);

        // the same for a locality on another host: only the variables it
        // needs are sent there
        HPX_PROCESS_EXPORT connecting_locality_launch
        prepare_connecting_locality_on_host(std::string const& host,
            std::string const& to_launch,
            std::vector<std::string> const& outer_args,
            std::vector<std::string> const& outer_env);

        // Hands the launcher the future of the id of the locality it
        // started, and returns at once: the future becomes ready once the
        // locality has connected, and fails if the launcher ended before.
        // The startup name is held until then.
        HPX_PROCESS_EXPORT child watch_connecting_locality(
            child launched, std::shared_ptr<startup_name> startup);

        // waits until the locality has connected under the given name and
        // keeps its id in the launcher, throws if the launcher ended before
        HPX_PROCESS_EXPORT child wait_for_connecting_locality(
            child launched, std::shared_ptr<startup_name> startup);
    }    // namespace detail

    /// \brief Launch an executable as a new HPX locality that connects to the
    ///        currently running (bootstrap) locality via TCP, without waiting
    ///        for it to connect.
    ///
    /// The same as the overload without a launch policy, except that it
    /// returns as soon as the child process has been started. The id of the
    /// new locality becomes available once it has connected:
    ///
    /// \code
    ///     process::child worker = process::launch_connecting_locality(
    ///         hpx::launch::async, "/opt/app/bin/worker");
    ///     hpx::future<hpx::id_type> locality = worker.locality();
    ///     if (locality.wait_for(std::chrono::seconds(30)) !=
    ///         hpx::future_status::ready)
    ///     {
    ///         worker.terminate(hpx::launch::sync);    // gave up waiting
    ///     }
    /// \endcode
    ///
    /// So a caller can bound the wait, and still end the process if the
    /// locality doesn't connect in time.
    ///
    /// \param policy     \a hpx::launch::async
    /// \param to_launch  Path to the executable to launch.
    /// \param outer_args Additional command-line arguments (see above).
    /// \param outer_env  Additional environment entries (see above).
    /// \param spawn_id   Optional identifier of the startup name (see above).
    ///
    /// \returns A \c child object representing the launched process. Its
    ///          \a child::locality() becomes ready with the id of the new
    ///          locality once it has connected, and fails with
    ///          hpx::error::network_error if the process ended before.
    ///
    /// \throws hpx::exception (or a derived type) if the child process could
    ///         not be started.
    HPX_PROCESS_EXPORT child launch_connecting_locality(
        hpx::launch::async_policy policy, std::string const& to_launch,
        std::vector<std::string> const& outer_args = {},
        std::vector<std::string> const& outer_env = {},
        std::optional<std::uint64_t> spawn_id = nullopt);

    /// \brief Launch an executable as a new HPX locality without waiting for
    ///        it to connect, with further initializers of the child process.
    ///
    /// The same as the overload above with \a hpx::launch::async.
    ///
    /// \param initializer  The first of the further initializers of the child
    ///                     process, for instance \a redirect_stdout.
    /// \param initializers The others.
    template <typename Initializer, typename... Initializers>
    child launch_connecting_locality(hpx::launch::async_policy,
        std::string const& to_launch,
        std::vector<std::string> const& outer_args,
        std::vector<std::string> const& outer_env,
        std::optional<std::uint64_t> spawn_id, Initializer&& initializer,
        Initializers&&... initializers)
    {
        detail::connecting_locality_launch const launch =
            detail::prepare_connecting_locality(
                to_launch, outer_args, outer_env, spawn_id);

        // Without wait_on_latch: the new locality is watched for instead.
        // The name is held from before the process starts (see
        // startup_name).
        auto startup = std::make_shared<detail::startup_name>(launch.latch);

        child launched = execute(hpx::find_here(), run_exe(launch.executable),
            set_args(launch.args), set_env(launch.env),
            start_in_dir(launch.directory),
            HPX_FORWARD(Initializer, initializer),
            HPX_FORWARD(Initializers, initializers)..., throw_on_error());

        return detail::watch_connecting_locality(
            HPX_MOVE(launched), HPX_MOVE(startup));
    }

    /// \brief Launch an executable as a new HPX locality that connects to the
    ///        currently running (bootstrap) locality via TCP, with further
    ///        initializers of the child process.
    ///
    /// The same as the overload above, with the given initializers added to
    /// those of the child process, for instance \a redirect_stdout,
    /// \a redirect_stderr or \a redirect_stdin to connect the new locality's
    /// standard streams to those of the calling locality.
    ///
    /// \param to_launch    Path to the executable to launch.
    /// \param outer_args   Additional command-line arguments (see above).
    /// \param outer_env    Additional environment entries (see above).
    /// \param spawn_id     Optional identifier of the startup name (see
    ///                     above).
    /// \param initializer  The first of the further initializers.
    /// \param initializers The others.
    ///
    /// \returns A \c child object representing the launched connecting-locality
    ///          process, once it has signaled startup completion. The id of
    ///          the new locality is known then: \a child::locality() is a
    ///          future of it, which becomes ready once the child component
    ///          has answered (\c locality(hpx::launch::sync) is the id).
    ///
    /// \throws hpx::exception as the overload above, also
    ///         \a hpx::error::network_error if the process ends before the
    ///         new locality has connected.
    template <typename Initializer, typename... Initializers>
    child launch_connecting_locality(std::string const& to_launch,
        std::vector<std::string> const& outer_args,
        std::vector<std::string> const& outer_env,
        std::optional<std::uint64_t> spawn_id, Initializer&& initializer,
        Initializers&&... initializers)
    {
        // watched as by the asynchronous launch, see above
        child launched = launch_connecting_locality(hpx::launch::async,
            to_launch, outer_args, outer_env, spawn_id,
            HPX_FORWARD(Initializer, initializer),
            HPX_FORWARD(Initializers, initializers)...);

        // rethrows if the process ended before the locality has connected
        launched.locality(hpx::launch::sync);
        return launched;
    }

    /// \brief Launch an executable on another host as a new HPX locality that
    ///        connects to the currently running (bootstrap) locality via TCP.
    ///
    /// The same as the overloads above, for a locality on the given host, for
    /// instance:
    ///
    /// \code
    /// process::launch_connecting_locality(
    ///     process::on_host("node07", process::ssh("-p 2222")),
    ///     "/opt/app/bin/worker", {"--hpx:threads=4"});
    /// \endcode
    ///
    /// The localities have to expect others to connect
    /// (`--hpx:expect-connecting-localities`), and all of them need an address
    /// (`--hpx:hpx`, `--hpx:agas`) that the new one can reach. Only a locality
    /// launched on this machine can connect if that is `127.0.0.1`.
    ///
    /// \param host         The host and the launcher that starts the program
    ///                     there (see \a hpx::process::on_host).
    /// \param to_launch    Path to the executable on that host. It runs in the
    ///                     directory of the executable.
    /// \param outer_args   Additional command-line arguments (see above).
    /// \param outer_env    Additional environment entries (see above). The
    ///                     environment of this process isn't sent to the host,
    ///                     except for the search path of shared libraries
    ///                     (`LD_LIBRARY_PATH`, on macOS `DYLD_LIBRARY_PATH`),
    ///                     but \a hpx::process::srun does so itself.
    ///                     `HPX_PARCEL_SERVER_ADDRESS` is the address of the
    ///                     new locality, if it isn't the one the name of the
    ///                     host resolves to on this machine.
    /// \param initializers Further initializers of the child process, for
    ///                     instance \a redirect_stdout.
    ///
    /// \returns A \c child object representing the launcher, once the new
    ///          locality has signaled startup completion. The launcher runs as
    ///          long as the locality, and its exit code is the one of the
    ///          locality. It isn't ended when the \c child object goes away.
    ///          The id of the new locality is known then:
    ///          \a child::locality() is a future of it, which becomes ready
    ///          once the child component has answered
    ///          (\c locality(hpx::launch::sync) is the id).
    ///
    /// \throws hpx::exception (or a derived type) if the launcher could not be
    ///         started, if it ended before the new locality has connected, or
    ///         if the new locality couldn't reach this one. A locality that
    ///         still runs when its launcher ends may connect later.
    template <typename... Initializers>
    child launch_connecting_locality(on_host_ const& host,
        std::string const& to_launch,
        std::vector<std::string> const& outer_args = {},
        std::vector<std::string> const& outer_env = {},
        Initializers&&... initializers)
    {
        detail::connecting_locality_launch const launch =
            detail::prepare_connecting_locality_on_host(
                host.host(), to_launch, outer_args, outer_env);

        // the name is held from before the process starts (see startup_name)
        auto startup = std::make_shared<detail::startup_name>(launch.latch);

        // throw_on_error comes before keep_startup_name: a launcher that
        // couldn't be run starts no locality, its name is released. Both
        // come before the caller's initializers (see keep_startup_name). The
        // launch is a statement of its own, startup must not be moved before
        // keep_startup_name has its copy.
        child launched = execute(hpx::find_here(), host, throw_on_error(),
            detail::keep_startup_name(startup), run_exe(launch.executable),
            set_args(launch.args), set_env(launch.env),
            start_in_dir(launch.directory),
            HPX_FORWARD(Initializers, initializers)...);

        return detail::wait_for_connecting_locality(
            HPX_MOVE(launched), HPX_MOVE(startup));
    }

    /// \brief Launch an executable on another host as a new HPX locality,
    ///        without waiting for it to connect.
    ///
    /// The same as the overload above without a launch policy, except that it
    /// returns as soon as the launcher has been started. Its
    /// \a child::locality() becomes ready with the id of the new locality
    /// once it has connected, and fails with hpx::error::network_error if the
    /// launcher ended before.
    ///
    /// \param policy       \a hpx::launch::async
    /// \param host         The host and the launcher that starts the program
    ///                     there (see \a hpx::process::on_host).
    /// \param to_launch    Path to the executable on that host.
    /// \param outer_args   Additional command-line arguments (see above).
    /// \param outer_env    Additional environment entries (see above).
    /// \param initializers Further initializers of the child process.
    ///
    /// \returns A \c child object representing the launcher.
    template <typename... Initializers>
    child launch_connecting_locality(hpx::launch::async_policy,
        on_host_ const& host, std::string const& to_launch,
        std::vector<std::string> const& outer_args = {},
        std::vector<std::string> const& outer_env = {},
        Initializers&&... initializers)
    {
        detail::connecting_locality_launch const launch =
            detail::prepare_connecting_locality_on_host(
                host.host(), to_launch, outer_args, outer_env);

        // the name is held from before the process starts (see startup_name)
        auto startup = std::make_shared<detail::startup_name>(launch.latch);

        // throw_on_error comes before keep_startup_name: a launcher that
        // couldn't be run starts no locality, its name is released. Both
        // come before the caller's initializers (see keep_startup_name).
        child launched = execute(hpx::find_here(), host, throw_on_error(),
            detail::keep_startup_name(startup), run_exe(launch.executable),
            set_args(launch.args), set_env(launch.env),
            start_in_dir(launch.directory),
            HPX_FORWARD(Initializers, initializers)...);

        // The launcher runs: the locality it starts may connect also if the
        // launcher ends before, so the name is kept until its id arrives (see
        // startup_name::keep).
        startup->keep();

        return detail::watch_connecting_locality(
            HPX_MOVE(launched), HPX_MOVE(startup));
    }
}    // namespace hpx::components::process
