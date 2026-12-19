//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/asio.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/components/process/child.hpp>
#include <hpx/components/process/process.hpp>
#include <hpx/components/process/server/child.hpp>
#include <hpx/components/process/wait_on_latch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

    ///////////////////////////////////////////////////////////////////////////////
    int get_arraylen(char** arr)
    {
        int count = 0;
        if (nullptr != arr)
        {
            while (nullptr != arr[count])
                ++count;    // simply count the strings
        }
        return count;
    }

    std::vector<std::string> get_environment()
    {
        std::vector<std::string> env;
#if defined(HPX_WINDOWS)
        int const len = get_arraylen(_environ);
        std::copy(&_environ[0], &_environ[len], std::back_inserter(env));
#elif defined(linux) || defined(__linux) || defined(__linux__) ||              \
    defined(__AIX__) || defined(__APPLE__) || defined(__FreeBSD__)
        int const len = get_arraylen(environ);
        std::copy(&environ[0], &environ[len], std::back_inserter(env));
#else
#error "Don't know, how to access the execution environment on this platform"
#endif
        return env;
    }

    // Replace any inherited entry for the given name. The environment is handed to
    // execve verbatim and getenv returns the first match, so appending alone would
    // leave an inherited entry shadowing the value set here.
    void set_env_var(std::vector<std::string>& env, std::string const& name,
        std::string const& value)
    {
        std::string const prefix = name + "=";

        env.erase(std::ranges::remove_if(env,
                      [&prefix](std::string const& entry) {
                          return entry.starts_with(prefix);
                      })
                      .begin(),
            env.end());

        env.push_back(prefix + value);
    }

    // entries of the form name=value, or a name for an empty value
    void set_env_vars(
        std::vector<std::string>& env, std::vector<std::string> const& entries)
    {
        std::ranges::for_each(entries, [&](std::string const& e) {
            if (std::size_t const pos = e.find('='); pos != std::string::npos)
            {
                set_env_var(env, e.substr(0, pos), e.substr(pos + 1));
            }
            else
            {
                set_env_var(env, e, "");
            }
        });
    }

    // the command line of a locality that connects to this one
    std::vector<std::string> get_arguments(
        std::string const& exe, std::vector<std::string> const& outer_args)
    {
        std::vector<std::string> args;
        args.emplace_back(exe);
        args.emplace_back("--hpx:ignore-batch-env");
        args.emplace_back("--hpx:run-hpx-main");

        // Force use of the TCP parcelport, which is the one that binds a port.
        args.emplace_back("--hpx:ini=hpx.parcel.tcp.priority=1000");
        args.emplace_back("--hpx:ini=hpx.parcel.bootstrap=tcp");

        // optionally pass additional arguments
        args.insert(args.end(), outer_args.begin(), outer_args.end());
        return args;
    }

    std::string get_agas_address()
    {
        return hpx::get_config_entry(
            "hpx.agas.address", HPX_INITIAL_IP_ADDRESS);
    }

    // where a new locality finds AGAS, and the name under which it finds the
    // promise it sends its id to (the variable is named after the latch that
    // was used before)
    void set_connection(std::vector<std::string>& env, std::string const& latch)
    {
        set_env_var(env, "HPX_AGAS_SERVER_ADDRESS", get_agas_address());
        set_env_var(env, "HPX_AGAS_SERVER_PORT",
            hpx::get_config_entry(
                "hpx.agas.port", std::to_string(HPX_INITIAL_IP_PORT)));

        // Hand the launched locality port 0 and let the operating system pick.
        set_env_var(env, "HPX_PARCEL_SERVER_PORT", "0");

        set_env_var(env, "HPX_ON_STARTUP_WAIT_ON_LATCH", latch);
    }

    // the IP address of a host
    std::string resolve(std::string const& host)
    {
        return hpx::util::map_hostnames().map(host, 0);
    }

    bool is_loopback(std::string const& address)
    {
        return address.starts_with("127.") || address == "::1";
    }

    bool is_this_machine(std::string const& address)
    {
        if (is_loopback(address))
            return true;

        try
        {
            return address == hpx::util::resolve_public_ip_address();
        }
        catch (hpx::exception const&)
        {
            return false;    // the name of this machine can't be resolved
        }
    }

    // the address of a new locality on the given host
    std::string get_parcel_address(std::string const& host)
    {
        // (ssh accepts user@host)
        std::string address;
        try
        {
            address = resolve(host.substr(host.rfind('@') + 1));
        }
        catch (hpx::exception const& e)
        {
            HPX_THROW_EXCEPTION(hpx::error::network_error,
                "hpx::components::process::launch_connecting_locality",
                "can't find the address of the host {}, it can be given by "
                "the environment entry HPX_PARCEL_SERVER_ADDRESS: {}",
                host, e.what());
        }

        // a locality on this machine is reached as this one is
        std::string const here =
            hpx::get_config_entry("hpx.parcel.address", HPX_INITIAL_IP_ADDRESS);
        if (is_this_machine(address))
            return here;

        std::string const agas = get_agas_address();
        if (is_loopback(resolve(agas)) || is_loopback(resolve(here)))
        {
            HPX_THROW_EXCEPTION(hpx::error::network_error,
                "hpx::components::process::launch_connecting_locality",
                "a locality on the host {} can't reach this one, whose "
                "address is {} (the one of AGAS is {}): use --hpx:hpx and "
                "--hpx:agas",
                host, here, agas);
        }
        return address;
    }
}    // namespace

namespace hpx::components::process {

    // What launch_connecting_locality starts: the executable, its arguments
    // and environment, and the name it reports its startup to
    detail::connecting_locality_launch detail::prepare_connecting_locality(
        std::string const& to_launch,
        std::vector<std::string> const& outer_args,
        std::vector<std::string> const& outer_env,
        std::optional<std::uint64_t> spawn_id)
    {
        hpx::filesystem::path const exe(to_launch);

        std::vector<std::string> args =
            get_arguments(hpx::filesystem::to_string(exe), outer_args);

        std::vector<std::string> env = get_environment();

        // optionally pass additional environment entries first
        set_env_vars(env, outer_env);

        std::string stem(hpx::filesystem::to_string(exe.stem()));
        if (spawn_id.has_value())
        {
            stem += "/" + std::to_string(*spawn_id);
        }
        else
        {
            // Ensure every launch without an explicit spawn_id still gets a
            // unique startup name, avoiding collisions between concurrent
            // launches of the same executable.
            // (only the number has to be unique, it publishes nothing)
            static std::atomic<std::uint64_t> next_launch_id{0};
            stem += "/" +
                std::to_string(
                    next_launch_id.fetch_add(1, std::memory_order_relaxed));
        }

        // Apply launcher-managed values last.
        set_connection(env, stem);
        set_env_var(env, "HPX_PARCEL_SERVER_ADDRESS", get_agas_address());

        return connecting_locality_launch{hpx::filesystem::to_string(exe),
            hpx::filesystem::to_string(exe.parent_path()), HPX_MOVE(args),
            HPX_MOVE(env), HPX_MOVE(stem)};
    }

    detail::connecting_locality_launch
    detail::prepare_connecting_locality_on_host(std::string const& host,
        std::string const& to_launch,
        std::vector<std::string> const& outer_args,
        std::vector<std::string> const& outer_env)
    {
        if (hpx::get_config_entry("hpx.expect_connecting_localities", "0") ==
            "0")
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "hpx::components::process::launch_connecting_locality",
                "this application doesn't expect localities to connect: use "
                "--hpx:expect-connecting-localities");
        }

        // The environment of this process belongs to this machine. The
        // executable was most likely built with the libraries found here, so
        // send the search path for them.
        std::vector<std::string> env;
#if defined(__APPLE__)
        constexpr char const* library_path = "DYLD_LIBRARY_PATH";
#else
        constexpr char const* library_path = "LD_LIBRARY_PATH";
#endif
        if (char const* const value = std::getenv(library_path);
            value != nullptr)
        {
            set_env_var(env, library_path, value);
        }
        set_env_vars(env, outer_env);

        constexpr char const* address = "HPX_PARCEL_SERVER_ADDRESS=";
        if (std::ranges::none_of(env,
                [&](std::string const& e) { return e.starts_with(address); }))
        {
            env.push_back(address + get_parcel_address(host));
        }

        // a name of its own for each launch (only the number has to be
        // unique, it publishes nothing)
        static std::atomic<std::uint64_t> next_launch_id{0};
        std::string latch = "on_host/" +
            std::to_string(hpx::get_locality_id()) + "/" +
            std::to_string(
                next_launch_id.fetch_add(1, std::memory_order_relaxed));
        set_connection(env, latch);

        // The locality runs in the directory of the executable, so a relative
        // path isn't valid there. (This is a path of the other host: a / at
        // the start makes it absolute, also if this is Windows.)
        std::size_t const name = to_launch.rfind('/') + 1;    // 0 if none
        std::string directory = name == 0 ? "." : to_launch.substr(0, name);
        std::string executable = to_launch.starts_with('/') ?
            to_launch :
            "./" + to_launch.substr(name);
        std::vector<std::string> args = get_arguments(executable, outer_args);

        return connecting_locality_launch{HPX_MOVE(executable),
            HPX_MOVE(directory), HPX_MOVE(args), HPX_MOVE(env),
            HPX_MOVE(latch)};
    }

    hpx::future<hpx::id_type> detail::expect_locality(std::string const& name)
    {
        // The new locality sends its id to this promise, which it finds under
        // the given name. Its future keeps it alive until then (the LCO the
        // locality sends to lives as long as the future's shared state), also
        // if the future is dropped: the continuation attached below is kept by
        // that shared state until it has run.
        hpx::distributed::promise<hpx::id_type> startup;
        hpx::future<hpx::id_type> id = startup.get_future();

        if (!hpx::agas::register_name(
                hpx::launch::sync, name, startup.get_id()))
        {
            // another launch waits for a locality under this name: the new
            // locality could connect to either one
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::components::process::wait_on_latch",
                "the name {} is used already, a new locality can't be waited "
                "for under it",
                name);
        }

        // The name is unregistered once the id has arrived, so that the names
        // of the started localities don't pile up. That is done before the
        // returned future gets the id, so a name can be used again as soon as
        // the launch is over.
        return id.then(hpx::launch::async,
            [name](hpx::future<hpx::id_type>&& f) -> hpx::id_type {
                hpx::error_code ec(hpx::throwmode::lightweight);
                hpx::agas::unregister_name(hpx::launch::sync, name, ec);
                return f.get();
            });
    }

    child detail::wait_for_connecting_locality(
        child launched, std::string const& latch)
    {
        // The new locality looks for this promise once it has connected. If
        // the launcher ends early, the locality may still be starting and has
        // to find the promise then: it outlives the future, see
        // expect_locality.
        hpx::future<hpx::id_type> startup = expect_locality(latch);

        // the launcher runs on this locality
        std::shared_ptr<server::child> const launcher =
            hpx::get_ptr<server::child>(hpx::launch::sync, launched.get_id());

        // Wait for the id by looking at it: waiting for it would block here
        // also if the launcher has ended, and waiting for the launcher needs an
        // OS thread as long as the locality runs.
        while (!startup.is_ready())
        {
            // (a locality that has connected may have exited already)
            if (std::optional<int> const exit_code =
                    launcher->try_get_exit_code();
                exit_code && !startup.is_ready())
            {
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "hpx::components::process::launch_connecting_locality",
                    "the launcher ended with the exit code {} before the new "
                    "locality has connected",
                    *exit_code);
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // The launcher doesn't know the locality it started, as it waited for
        // nothing: it gets its id here, before its client is handed out.
        launcher->set_locality(startup.get());
        return launched;
    }

    // Launch the given executable as a connecting HPX locality
    child launch_connecting_locality(std::string const& to_launch,
        std::vector<std::string> const& outer_args,
        std::vector<std::string> const& outer_env,
        std::optional<std::uint64_t> spawn_id)
    {
        detail::connecting_locality_launch const launch =
            detail::prepare_connecting_locality(
                to_launch, outer_args, outer_env, spawn_id);

        // clang-format off
        return process::execute(hpx::find_here(),
            process::run_exe(launch.executable),
            process::set_args(launch.args),
            process::set_env(launch.env),
            process::start_in_dir(launch.directory),
            process::throw_on_error(),
            process::wait_on_latch(launch.latch));
        // clang-format on
    }
}    // namespace hpx::components::process
