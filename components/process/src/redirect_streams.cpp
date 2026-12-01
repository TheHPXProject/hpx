//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/components/process/redirect_streams.hpp>

#include <cstddef>
#include <exception>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#if !defined(HPX_WINDOWS)
#include <cerrno>
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#endif

namespace hpx::components::process::detail {

    // Runs on the locality that called execute: writes a chunk of the
    // child's output to its standard output or error.
    void write_std_stream(int which, std::string const& data)
    {
        std::ostream& os = which == static_cast<int>(std_stream::error) ?
            std::cerr :
            std::cout;
        os.write(data.data(), static_cast<std::streamsize>(data.size()));
        os.flush();
    }

    // Runs on the locality that called execute: the next line of its
    // standard input (with its line end, if it has one), none at its end.
    // std::cin blocks, so it is read on an OS thread.
    std::optional<std::string> read_std_input()
    {
        return hpx::run_as_os_thread([]() -> std::optional<std::string> {
            std::string line;
            if (!std::getline(std::cin, line))
                return std::nullopt;

            // a last line without its line end stays without it
            if (!std::cin.eof())
                line += '\n';
            return line;
        }).get();
    }
}    // namespace hpx::components::process::detail

HPX_PLAIN_ACTION_ID(hpx::components::process::detail::write_std_stream,
    hpx_components_process_write_std_stream_action,
    hpx::actions::process_write_std_stream_action_id)
HPX_PLAIN_ACTION_ID(hpx::components::process::detail::read_std_input,
    hpx_components_process_read_std_input_action,
    hpx::actions::process_read_std_input_action_id)

namespace hpx::components::process::detail {

    namespace {

        // what is in the pipe (blocks until there is something), empty at
        // its end
        std::string read_chunk(pipe_handle h)
        {
            char buffer[4096];
#if defined(HPX_WINDOWS)
            DWORD n = 0;
            if (!::ReadFile(h, buffer, sizeof(buffer), &n, nullptr) || n == 0)
                return {};
            return std::string(buffer, n);
#else
            ssize_t n;
            do
            {
                // bounded by the buffer's size
                n = ::read(h, buffer, sizeof(buffer));    // flawfinder: ignore
            } while (n == -1 && errno == EINTR);
            if (n <= 0)
                return {};
            return std::string(buffer, static_cast<std::size_t>(n));
#endif
        }

        // writes all of data into the pipe; false if the child no longer
        // reads (its end is closed)
        bool write_all(pipe_handle h, std::string const& data)
        {
            char const* p = data.data();
            std::size_t left = data.size();
#if defined(HPX_WINDOWS)
            while (left != 0)
            {
                DWORD n = 0;
                if (!::WriteFile(h, p, static_cast<DWORD>(left), &n, nullptr))
                {
                    return false;
                }
                p += n;
                left -= n;
            }
            return true;
#else
            // a write into a pipe nobody reads raises SIGPIPE, which ends an
            // HPX locality: suppress it for this write
#if defined(F_SETNOSIGPIPE)
            ::fcntl(h, F_SETNOSIGPIPE, 1);
#else
            sigset_t pipe_signal;
            sigemptyset(&pipe_signal);
            sigaddset(&pipe_signal, SIGPIPE);
            sigset_t old_mask;
            pthread_sigmask(SIG_BLOCK, &pipe_signal, &old_mask);
#endif
            bool written = true;
            while (left != 0)
            {
                ssize_t const n = ::write(h, p, left);
                if (n == -1)
                {
                    if (errno == EINTR)
                        continue;
                    written = false;
                    break;
                }
                p += n;
                left -= static_cast<std::size_t>(n);
            }
#if !defined(F_SETNOSIGPIPE)
            if (!written && errno == EPIPE)
            {
                // consume the SIGPIPE this write raised
                timespec const no_wait{0, 0};
                sigtimedwait(&pipe_signal, nullptr, &no_wait);
            }
            pthread_sigmask(SIG_SETMASK, &old_mask, nullptr);
#endif
            return written;
#endif
        }
    }    // namespace

    void close_pipe_handle(pipe_handle h) noexcept
    {
#if defined(HPX_WINDOWS)
        ::CloseHandle(h);
#else
        ::close(h);
#endif
    }

#if defined(HPX_WINDOWS)
    void make_inheritable(pipe_handle h)
    {
        ::SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    }
#endif

    namespace {

        // The thread is unregistered and the pipe end closed on every way
        // out of the forwarding, also when it throws.
        class forwarding_guard
        {
        public:
            forwarding_guard(hpx::runtime* rt, pipe_handle h) noexcept
              : rt_(rt)
              , h_(h)
            {
            }
            ~forwarding_guard()
            {
                close_pipe_handle(h_);
                hpx::unregister_thread(rt_);
            }

            forwarding_guard(forwarding_guard const&) = delete;
            forwarding_guard& operator=(forwarding_guard const&) = delete;

        private:
            hpx::runtime* rt_;
            pipe_handle h_;
        };

        // Runs f on an OS thread of its own, registered with the runtime (so
        // that it can call actions): the reads and writes of a pipe block
        // for as long as the child takes, which neither an HPX thread nor a
        // thread of the I/O pool (there are few) may. f must not throw.
        template <typename F>
        void run_on_registered_thread(char const* name, pipe_handle h, F&& f)
        {
            std::thread([name, h, rt = hpx::get_runtime_ptr(),
                            f = HPX_FORWARD(F, f)]() mutable {
                hpx::register_thread(rt, name);
                forwarding_guard const guard(rt, h);
                f();
            }).detach();
        }
    }    // namespace

    hpx::future<void> forward_output(
        pipe_handle source, std_stream which, hpx::id_type const& caller)
    {
        hpx::promise<void> done;
        hpx::future<void> result = done.get_future();

        run_on_registered_thread("process_redirect_output", source,
            [source, which, caller, done = HPX_MOVE(done)]() mutable {
                // ends here, while the thread is still registered
                hpx::promise<void> finished = HPX_MOVE(done);
                try
                {
                    // each chunk is written before the next is read, in order
                    while (true)
                    {
                        std::string const chunk = read_chunk(source);
                        if (chunk.empty())
                            break;
                        hpx::sync<
                            hpx_components_process_write_std_stream_action>(
                            caller, static_cast<int>(which), chunk);
                    }
                    finished.set_value();
                }
                catch (...)
                {
                    // for instance, the calling locality is gone: wait_for_exit
                    // reports it
                    finished.set_exception(std::current_exception());
                }
            });

        return result;
    }

    void forward_input(pipe_handle sink, hpx::id_type const& caller)
    {
        run_on_registered_thread(
            "process_redirect_input", sink, [sink, caller]() {
                try
                {
                    while (true)
                    {
                        std::optional<std::string> const line = hpx::sync<
                            hpx_components_process_read_std_input_action>(
                            caller);
                        if (!line || !write_all(sink, *line))
                            break;
                    }
                }
                catch (...)    // NOLINT(bugprone-empty-catch)
                {
                    // for instance, the calling locality is gone: the child
                    // sees the end of its input (the pipe is closed)
                }
            });
    }
}    // namespace hpx::components::process::detail
