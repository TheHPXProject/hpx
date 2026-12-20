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
#include <hpx/modules/logging.hpp>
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
#if defined(HPX_WINDOWS)
#include <cstring>
#endif
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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

    enum class env_target
    {
        local,
        posix_host
    };

    // The prefix includes the '=' so a longer name cannot match.
    bool has_env_prefix(std::string const& entry, std::string_view prefix,
        [[maybe_unused]] env_target target)
    {
#if defined(HPX_WINDOWS)
        if (target == env_target::local)
            return ::_strnicmp(entry.c_str(), prefix.data(), prefix.size()) ==
                0;
#endif
        return entry.starts_with(prefix);
    }

    // Replace any inherited entry for the given name. The environment is handed to
    // execve verbatim and getenv returns the first match, so appending alone would
    // leave an inherited entry shadowing the value set here.
    void set_env_var(std::vector<std::string>& env, std::string const& name,
        std::string const& value, env_target target = env_target::local)
    {
        std::string const prefix = name + "=";

        env.erase(std::ranges::remove_if(env,
                      [&prefix, target](std::string const& entry) {
                          return has_env_prefix(entry, prefix, target);
                      })
                      .begin(),
            env.end());

        env.push_back(prefix + value);
    }

    // entries of the form name=value, or a name for an empty value
    void set_env_vars(std::vector<std::string>& env,
        std::vector<std::string> const& entries,
        env_target target = env_target::local)
    {
        std::ranges::for_each(entries, [&](std::string const& e) {
            if (std::size_t const pos = e.find('='); pos != std::string::npos)
            {
                set_env_var(env, e.substr(0, pos), e.substr(pos + 1), target);
            }
            else
            {
                set_env_var(env, e, "", target);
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

        // Optionally pass additional arguments. The name the new locality
        // reports its id under is the launch's own (see set_connection): a
        // setting given here would override it, and the locality would report
        // to another launch waiting under that name, or to none.
        for (std::string const& arg : outer_args)
        {
            if (arg.find("hpx.on_startup.wait_on_latch") != std::string::npos)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::components::process::launch_connecting_locality",
                    "the argument {} would change the name under which the "
                    "new locality reports its id, which belongs to the launch",
                    arg);
            }
        }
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
    void set_connection(std::vector<std::string>& env, std::string const& latch,
        env_target target = env_target::local)
    {
        set_env_var(env, "HPX_AGAS_SERVER_ADDRESS", get_agas_address(), target);
        set_env_var(env, "HPX_AGAS_SERVER_PORT",
            hpx::get_config_entry(
                "hpx.agas.port", std::to_string(HPX_INITIAL_IP_PORT)),
            target);

        // Hand the launched locality port 0 and let the operating system pick.
        set_env_var(env, "HPX_PARCEL_SERVER_PORT", "0", target);

        set_env_var(env, "HPX_ON_STARTUP_WAIT_ON_LATCH", latch, target);
    }

    // the IP address of a host
    std::string resolve(std::string const& host)
    {
        return hpx::util::map_hostnames().map(host, 0);
    }

    // Whether the address (or, for a locality reachable on several networks,
    // each address of the comma separated list) is a loopback address, which
    // can't be reached from another host
    bool is_loopback(std::string const& address)
    {
        std::vector<std::string> const addresses =
            hpx::util::split_address_list(address);
        return !addresses.empty() &&
            std::ranges::all_of(addresses, [](std::string const& a) {
                return a.starts_with("127.") || a == "::1";
            });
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

    // The number of the next launch from this locality that gets an
    // automatic startup name. Local launches and launches on another host
    // count with the same number, so that their names never collide, even
    // for an executable named like the prefix of the others ("on_host").
    // (relaxed: only the number has to be unique, it publishes nothing)
    std::uint64_t next_launch_number() noexcept
    {
        static std::atomic<std::uint64_t> next{0};
        return next.fetch_add(1, std::memory_order_relaxed);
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
            // Every launch without an explicit spawn_id still gets a unique
            // startup name, so that concurrent launches of the same
            // executable don't collide. The name has two parts, the id of
            // this locality and a number counted here: an explicit spawn_id
            // gives one part, so the two never collide, and neither do the
            // names chosen by different localities (they all use the same
            // AGAS namespace).
            stem += "/" + std::to_string(hpx::get_locality_id()) + "/" +
                std::to_string(next_launch_number());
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
            set_env_var(env, library_path, value, env_target::posix_host);
        }
        set_env_vars(env, outer_env, env_target::posix_host);

        constexpr char const* address = "HPX_PARCEL_SERVER_ADDRESS=";
        if (std::ranges::none_of(env,
                [&](std::string const& e) { return e.starts_with(address); }))
        {
            env.push_back(address + get_parcel_address(host));
        }

        // a name of its own for each launch (the number is shared with the
        // automatic names of local launches, see next_launch_number)
        std::string latch = "on_host/" +
            std::to_string(hpx::get_locality_id()) + "/" +
            std::to_string(next_launch_number());
        set_connection(env, latch, env_target::posix_host);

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

    detail::startup_name::startup_name(std::string name)
      : name_(HPX_MOVE(name))
      , released_(std::make_shared<std::atomic<bool>>(false))
    {
        // The new locality sends its id to this promise, which it finds under
        // the name. The promise keeps itself alive until it has a value (the
        // id it is registered with doesn't), which is why it is completed
        // with an error if nobody will send the id (see the destructor).
        hpx::future<hpx::id_type> id = startup_.get_future();

        // completes the promise if the name can't be registered (nothing
        // has been sent to it then)
        auto const abandon = [this]() noexcept {
            try
            {
                startup_.set_exception(
                    HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::components::process::wait_on_latch",
                        "the startup name couldn't be registered"));
            }
            catch (...)    // NOLINT(bugprone-empty-catch)
            {
                // (it can't have a value yet, nothing else can fail)
            }
        };

        bool registered = false;
        try
        {
            registered = hpx::agas::register_name(
                hpx::launch::sync, name_, startup_.get_id());
        }
        catch (...)
        {
            abandon();
            throw;
        }

        if (!registered)
        {
            // another launch waits for a locality under this name: the new
            // locality could connect to either one
            abandon();
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::components::process::wait_on_latch",
                "the name {} is used already, a new locality can't be waited "
                "for under it",
                name_);
        }

        reported_ = id.share();

        // The name is unregistered once the id has arrived, so that the names
        // of the started localities don't pile up. That is done before
        // locality() gets the id, so a name can be used again as soon as the
        // launch is over. It is done only if the destructor hasn't released
        // the name before (see released_).
        //
        // A failure to unregister doesn't fail the launch: the locality runs
        // and is connected, and the caller needs the child to control it. The
        // name left behind only keeps a later launch from using the same
        // name, which the launch functions don't do unless they are given
        // the same spawn_id again (that launch then fails with
        // bad_parameter, without starting a process).
        locality_ = reported_.then(hpx::launch::async,
            [name = name_, released = released_](
                hpx::shared_future<hpx::id_type> const& f) -> hpx::id_type {
                // (relaxed: the flag only decides who unregisters, and
                // publishes nothing; read-modify-write operations on it are
                // ordered anyway, so exactly one of them sees false)
                if (!released->exchange(true, std::memory_order_relaxed))
                {
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    hpx::agas::unregister_name(hpx::launch::sync, name, ec);
                    if (ec)
                    {
                        LRT_(warning).format(
                            "launch_connecting_locality: couldn't unregister "
                            "the startup name {} of a new locality: {}",
                            name, ec.get_message());
                    }
                }
                return f.get();
            });
    }

    detail::startup_name::~startup_name()
    {
        // A process that may still connect was started (see keep()): the name
        // and the promise are kept until its id arrives, which the
        // continuation then releases.
        if (keep_)
            return;

        // Otherwise nobody sends an id to the promise anymore, unless it has
        // arrived already. The registration is released here, unless the
        // continuation does so (it has received the id). Either one releases
        // it, never both, so the name of a launch that has registered it since
        // isn't unregistered. (relaxed, as in the continuation)
        if (released_->exchange(true, std::memory_order_relaxed))
            return;

        // A failure is logged as in the continuation: the name left behind
        // keeps a later launch with the same spawn_id from starting (it fails
        // with bad_parameter). Failing to unregister a name on the locality
        // that registered it means that AGAS doesn't work anymore, there is
        // nothing to retry.
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::agas::unregister_name(hpx::launch::sync, name_, ec);
        if (ec)
        {
            LRT_(warning).format(
                "launch_connecting_locality: couldn't unregister the startup "
                "name {} of a locality that didn't connect: {}",
                name_, ec.get_message());
        }

        // Only completing the promise frees it, and the continuation waiting
        // for it. (If the id has arrived just now, the promise is complete
        // already and this fails, which is ignored: the caller then gets it.)
        try
        {
            startup_.set_exception(HPX_GET_EXCEPTION(hpx::error::broken_promise,
                "hpx::components::process::wait_on_latch",
                "the launch of the locality failed before it has connected, "
                "nobody sends its id under the name " +
                    name_));
        }
        catch (...)    // NOLINT(bugprone-empty-catch)
        {
            // (the id has arrived meanwhile)
        }
    }

    child detail::watch_connecting_locality(
        child launched, std::shared_ptr<startup_name> startup)
    {
        // The launcher runs on this locality. Holding it here keeps the
        // component alive until the watch below has ended, also if all of
        // its clients went away meanwhile.
        std::shared_ptr<server::child> launcher =
            hpx::get_ptr<server::child>(hpx::launch::sync, launched.get_id());

        // Watch for the id on a thread of its own, by looking at it: waiting
        // for it would block also if the launcher has ended, and waiting for
        // the launcher needs an OS thread as long as the locality runs. The
        // watch ends once the id has arrived, or the launcher has ended (as
        // terminate() makes it, for a caller that gives up waiting). It holds
        // the startup name until then.
        hpx::shared_future<hpx::id_type> locality = hpx::async(
            [launcher, startup = HPX_MOVE(startup)]() mutable -> hpx::id_type {
                // Whether the locality has connected is told by the arrival
                // of its id, not by the name being unregistered afterwards: a
                // locality may exit as soon as it has sent its id, before
                // that.
                hpx::shared_future<hpx::id_type> const reported =
                    startup->reported();
                while (!reported.is_ready())
                {
                    // (a locality that has connected may have exited already)
                    if (std::optional<int> const exit_code =
                            launcher->try_get_exit_code();
                        exit_code && !reported.is_ready())
                    {
                        // If the process that ended was the program itself,
                        // nobody sends an id to the promise anymore: the name
                        // is released now, and the promise completed (see
                        // startup_name), before the future fails, so that the
                        // name can be used again as soon as the caller learns
                        // that the launch has failed. A launcher on another
                        // host may have left the locality running, the name
                        // and the promise are kept then (see
                        // startup_name::keep).
                        //
                        // The id may arrive just between the check above and
                        // the reset: the continuation in startup_name then
                        // claims the release before the destructor can, and
                        // the destructor leaves the name alone. The
                        // continuation's future (which outlives startup_name)
                        // tells when it has unregistered the name.
                        hpx::shared_future<hpx::id_type> const released =
                            startup->locality();
                        startup.reset();

                        // Once the promise is complete (the id arrived, or
                        // the destructor completed it with an error), the
                        // continuation runs, and the launch fails only after
                        // it has finished, so that a retry under the same
                        // spawn_id finds the name free. A promise that isn't
                        // complete was kept (startup_name::keep), nobody
                        // unregisters the name then, and nothing is waited
                        // for. (This thread isn't the caller's, see above.)
                        //
                        // This asks again on purpose: the promise may have
                        // been completed since the check above, by the
                        // locality or by the reset (cppcheck takes
                        // is_ready() for a value that can't change).
                        // cppcheck-suppress oppositeInnerCondition
                        if (reported.is_ready())
                        {
                            released.wait();

                            // The id arrived after all: the locality has
                            // connected, its launcher ended only afterwards
                            // (a promise that the reset has completed holds
                            // an error, the launch has failed then).
                            if (!reported.has_exception())
                            {
                                return released.get();
                            }
                        }

                        HPX_THROW_EXCEPTION(hpx::error::network_error,
                            "hpx::components::process::"
                            "launch_connecting_locality",
                            "the launcher ended with the exit code {} before "
                            "the new locality has connected",
                            *exit_code);
                    }
                    hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
                }

                // the id, once the name has been unregistered (see
                // startup_name)
                return startup->locality().get();
            });

        // The launcher doesn't know the locality it started, as it waited for
        // nothing: it gets the future of its id here, before its client is
        // handed out.
        launcher->set_locality(HPX_MOVE(locality));
        return launched;
    }

    child detail::wait_for_connecting_locality(
        child launched, std::shared_ptr<startup_name> startup)
    {
        // The launcher runs (execute() returned it): the locality it starts
        // may connect also if the launcher ends before, so the name is kept
        // until its id arrives (see startup_name::keep).
        startup->keep();

        child watched =
            watch_connecting_locality(HPX_MOVE(launched), HPX_MOVE(startup));

        // rethrows if the launcher ended before the locality has connected
        watched.locality(hpx::launch::sync);
        return watched;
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

    // The same, without waiting for the new locality to connect
    child launch_connecting_locality(hpx::launch::async_policy,
        std::string const& to_launch,
        std::vector<std::string> const& outer_args,
        std::vector<std::string> const& outer_env,
        std::optional<std::uint64_t> spawn_id)
    {
        detail::connecting_locality_launch const launch =
            detail::prepare_connecting_locality(
                to_launch, outer_args, outer_env, spawn_id);

        // Without wait_on_latch: the new locality is watched for instead.
        // The name is held from before the process starts (see
        // startup_name), and released if it can't be started.
        auto startup = std::make_shared<detail::startup_name>(launch.latch);

        // clang-format off
        return detail::watch_connecting_locality(
            process::execute(hpx::find_here(),
                process::run_exe(launch.executable),
                process::set_args(launch.args),
                process::set_env(launch.env),
                process::start_in_dir(launch.directory),
                process::throw_on_error()),
            HPX_MOVE(startup));
        // clang-format on
    }
}    // namespace hpx::components::process
