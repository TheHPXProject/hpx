//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/threading.hpp>

#include <hpx/components/process/redirect_streams.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <deque>
#include <exception>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#if !defined(HPX_WINDOWS)
#include <cerrno>
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>
#endif

namespace hpx::components::process::detail {

    namespace {

        // The pause of a forwarding that has nothing to do: 100 us at first,
        // doubled up to 10 ms, back to the start after progress. The
        // forwarding threads are HPX threads that never block in a read or
        // write (so that the runtime knows them, waits for them and can
        // stop them); they suspend in these pauses instead.
        class backoff
        {
        public:
            void pause()
            {
                hpx::this_thread::sleep_for(pause_);
                pause_ = (std::min) (pause_ * 2, longest);
            }

            void reset() noexcept
            {
                pause_ = first;
            }

            static constexpr std::chrono::microseconds first{100};
            static constexpr std::chrono::microseconds longest{10000};

        private:
            std::chrono::microseconds pause_ = first;
        };

        // How long the locality that called execute waits for a line of its
        // standard input before it answers that there is none yet: its
        // action doesn't wait for long, so that nothing waits on it after
        // the child has gone.
        constexpr std::chrono::milliseconds longest_input_wait{100};

        // std::cin, read by an OS thread of its own (std::getline blocks,
        // and nothing can interrupt it), one line at a time and only when a
        // child asks for one. The thread doesn't call into HPX and isn't
        // joined: one still waiting for a line keeps neither the runtime nor
        // its thread pools from stopping. A line read after the child that
        // asked for it has gone stays here for the next one, as does a line
        // (or its rest) a child could no longer take (see settle).
        class std_input_reader
        {
        public:
            enum class result
            {
                line,
                none_yet,
                end
            };

            // a line if there is one, else starts a read if none runs. A line
            // taken is on loan until the forwarding that took it settles it
            // (it was delivered, or it is given back); the end of the input
            // is reported only once no line is on loan, as one given back
            // still goes to the next child.
            result try_take(std::string& line)
            {
                std::lock_guard<std::mutex> l(state_->mtx);
                if (!state_->lines.empty())
                {
                    line = HPX_MOVE(state_->lines.front());
                    state_->lines.pop_front();
                    ++state_->on_loan;
                    return result::line;
                }
                if (state_->at_end)
                    return state_->on_loan == 0 ? result::end :
                                                  result::none_yet;
                if (!state_->reading)
                {
                    // a thread that can't be started leaves no read
                    // running: the next request tries again (the error
                    // goes to the asking forwarding)
                    std::thread reader(&read_line, state_);
                    reader.detach();
                    state_->reading = true;
                }
                return result::none_yet;
            }

            // settles a line on loan: what of it wasn't delivered (if
            // anything) is first in line again
            void settle(std::string rest)
            {
                std::lock_guard<std::mutex> l(state_->mtx);
                if (state_->on_loan != 0)
                    --state_->on_loan;
                if (!rest.empty())
                    state_->lines.push_front(HPX_MOVE(rest));
            }

            static std_input_reader& get()
            {
                static std_input_reader reader;
                return reader;
            }

        private:
            struct state
            {
                std::mutex mtx;
                std::deque<std::string> lines;
                std::size_t on_loan = 0;
                bool reading = false;
                bool at_end = false;
            };

            // reads a line; a read that fails, also one that throws (std::cin
            // may have exceptions enabled), is the end of the input
            static void read_line(std::shared_ptr<state> s) noexcept
            {
                std::string line;
                bool read = false;
                try
                {
                    read = static_cast<bool>(std::getline(std::cin, line));
                    // a last line without its line end stays without it
                    if (read && !std::cin.eof())
                        line += '\n';
                }
                catch (...)
                {
                    // the input ends either way
                    read = false;
                }
                // what std::getline extracted before it failed is kept only
                // at the end of the input (a last line without its line
                // end, also with eofbit in the exception mask), not after a
                // stream error, where the line may be cut off anywhere
                bool const keep_partial =
                    !read && !line.empty() && std::cin.eof() && !std::cin.bad();

                std::lock_guard<std::mutex> l(s->mtx);
                if (keep_partial)
                    s->lines.push_back(line);
                if (read)
                    s->lines.push_back(HPX_MOVE(line));
                else
                    s->at_end = true;
                s->reading = false;
            }

            // shared with the reading thread, which may outlive the reader
            std::shared_ptr<state> state_ = std::make_shared<state>();
        };
    }    // namespace

    // Runs on the locality that called execute: writes a chunk of the
    // child's output to its standard output or error. A failed write is
    // reported to the forwarding (and so by wait_for_exit); the stream's
    // state is cleared, so that the stream stays usable for the rest of
    // the program.
    void write_std_stream(int which, std::string const& data)
    {
        std::ostream& os = which == static_cast<int>(std_stream::error) ?
            std::cerr :
            std::cout;
        os.write(data.data(), static_cast<std::streamsize>(data.size()));
        os.flush();
        if (!os)
        {
            os.clear();
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::write_std_stream",
                "writing the child's output to this locality's standard "
                "stream failed");
        }
    }

    // Runs on the locality that called execute: the next line of its
    // standard input (with its line end, if it has one), none at its end,
    // and an empty string if no line came within longest_input_wait (a line
    // is never empty: an empty line is its line end). The asking forwarding
    // says whether it delivered the line it took before (which settles it).
    std::optional<std::string> read_std_input(bool delivered)
    {
        auto const deadline =
            std::chrono::steady_clock::now() + longest_input_wait;
        std_input_reader& reader = std_input_reader::get();
        if (delivered)
            reader.settle({});
        backoff wait;
        while (true)
        {
            std::string line;
            switch (reader.try_take(line))
            {
            case std_input_reader::result::line:
                return line;
            case std_input_reader::result::end:
                return std::nullopt;
            case std_input_reader::result::none_yet:
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline)
                return std::string();
            wait.pause();
        }
    }

    // Runs on the locality that called execute: settles the line
    // read_std_input gave a forwarding that asks for no further line. What
    // its child could no longer take (it has gone) is first in line again
    // for the next child; nothing is left of a delivered line.
    void unread_std_input(std::string const& rest)
    {
        std_input_reader::get().settle(rest);
    }
}    // namespace hpx::components::process::detail

HPX_PLAIN_ACTION_ID(hpx::components::process::detail::write_std_stream,
    hpx_components_process_write_std_stream_action,
    hpx::actions::process_write_std_stream_action_id)
HPX_PLAIN_ACTION_ID(hpx::components::process::detail::read_std_input,
    hpx_components_process_read_std_input_action,
    hpx::actions::process_read_std_input_action_id)
HPX_PLAIN_ACTION_ID(hpx::components::process::detail::unread_std_input,
    hpx_components_process_unread_std_input_action,
    hpx::actions::process_unread_std_input_action_id)

namespace hpx::components::process::detail {

    namespace {

        // closes a pipe end (and on Windows the child's handle) on every way
        // out of a forwarding
        class handle_guard
        {
        public:
            explicit handle_guard(pipe_handle h) noexcept
              : h_(h)
            {
            }
            ~handle_guard()
            {
                close_pipe_handle(h_);
            }

            handle_guard(handle_guard const&) = delete;
            handle_guard& operator=(handle_guard const&) = delete;

        private:
            pipe_handle h_;
        };

        // the handles of an input forwarding, closed once it ends
        class input_handles
        {
        public:
            input_handles(
                pipe_handle sink, [[maybe_unused]] child_handle child) noexcept
              : sink_(sink)
#if defined(HPX_WINDOWS)
              , child_(child)
#endif
            {
            }
            ~input_handles()
            {
                close_pipe_handle(sink_);
#if defined(HPX_WINDOWS)
                if (child_ != nullptr)
                    ::CloseHandle(child_);
#endif
            }

            input_handles(input_handles const&) = delete;
            input_handles& operator=(input_handles const&) = delete;

        private:
            pipe_handle sink_;
#if defined(HPX_WINDOWS)
            child_handle child_;
#endif
        };

        enum class read_result
        {
            data,
            none_yet,
            end
        };

        [[noreturn]] void pipe_read_failed()
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::forward_output",
                "reading the child's output from its pipe failed");
        }

        // what is in the pipe, without waiting for it: end once every
        // writer has closed its end; throws for any other error
        read_result read_available(pipe_handle h, std::string& chunk)
        {
            char buffer[4096];
#if defined(HPX_WINDOWS)
            DWORD available = 0;
            if (!::PeekNamedPipe(h, nullptr, 0, nullptr, &available, nullptr))
            {
                if (::GetLastError() == ERROR_BROKEN_PIPE)
                    return read_result::end;    // the writers are gone
                pipe_read_failed();
            }
            if (available == 0)
                return read_result::none_yet;

            DWORD n = 0;
            DWORD const wanted =
                (std::min) (available, static_cast<DWORD>(sizeof(buffer)));
            if (!::ReadFile(h, buffer, wanted, &n, nullptr))
            {
                if (::GetLastError() == ERROR_BROKEN_PIPE)
                    return read_result::end;
                pipe_read_failed();
            }
            if (n == 0)
                return read_result::end;
            chunk.assign(buffer, n);
            return read_result::data;
#else
            ssize_t n;
            do
            {
                // bounded by the buffer's size
                n = ::read(h, buffer, sizeof(buffer));    // flawfinder: ignore
            } while (n == -1 && errno == EINTR);

            if (n > 0)
            {
                chunk.assign(buffer, static_cast<std::size_t>(n));
                return read_result::data;
            }
            if (n == 0)
                return read_result::end;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return read_result::none_yet;
            pipe_read_failed();
#endif
        }

        // A write of what fits into the pipe now, without waiting: the
        // bytes written (maybe 0), or -1 if the child no longer reads.
        std::ptrdiff_t write_some(pipe_handle h, char const* p, std::size_t n)
        {
#if defined(HPX_WINDOWS)
            // the pipe end is in PIPE_NOWAIT mode (see forward_input); a
            // request fits into a DWORD (the caller writes the rest)
            DWORD const request = static_cast<DWORD>((std::min) (n,
                std::size_t((std::numeric_limits<DWORD>::max)())));
            DWORD written = 0;
            if (!::WriteFile(h, p, request, &written, nullptr))
                return -1;
            return static_cast<std::ptrdiff_t>(written);
#else
            // a write into a pipe nobody reads raises SIGPIPE, which ends an
            // HPX locality: suppress it for this write (the thread doesn't
            // suspend while the signal is blocked)
#if defined(F_SETNOSIGPIPE)
            ::fcntl(h, F_SETNOSIGPIPE, 1);
#else
            sigset_t pipe_signal;
            sigemptyset(&pipe_signal);
            sigaddset(&pipe_signal, SIGPIPE);
            sigset_t old_mask;
            pthread_sigmask(SIG_BLOCK, &pipe_signal, &old_mask);
#endif
            ssize_t written;
            do
            {
                written = ::write(h, p, n);
            } while (written == -1 && errno == EINTR);

            std::ptrdiff_t result = written;
            if (written == -1)
                result = errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
#if !defined(F_SETNOSIGPIPE)
            if (written == -1 && errno == EPIPE)
            {
                // consume the SIGPIPE this write raised
                timespec const no_wait{0, 0};
                sigtimedwait(&pipe_signal, nullptr, &no_wait);
            }
            pthread_sigmask(SIG_SETMASK, &old_mask, nullptr);
#endif
            return result;
#endif
        }

        // writes all of data into the pipe, pausing while it is full: the
        // bytes written, fewer than all if the child no longer reads
        std::size_t write_all(pipe_handle h, std::string const& data)
        {
            char const* p = data.data();
            std::size_t left = data.size();
            backoff wait;
            while (left != 0)
            {
                std::ptrdiff_t const n = write_some(h, p, left);
                if (n < 0)
                    break;
                if (n == 0)
                {
                    wait.pause();
                    continue;
                }
                p += n;
                left -= static_cast<std::size_t>(n);
                wait.reset();
            }
            return data.size() - left;
        }

        // whether the child is gone (Windows: it has exited; POSIX: no
        // reader is left on the pipe)
        bool child_gone([[maybe_unused]] pipe_handle sink,
            [[maybe_unused]] child_handle child)
        {
#if defined(HPX_WINDOWS)
            return ::WaitForSingleObject(child, 0) == WAIT_OBJECT_0;
#else
            pollfd p{sink, POLLOUT, 0};
            return ::poll(&p, 1, 0) == 1 && (p.revents & (POLLERR | POLLHUP));
#endif
        }

        // false if the pipe end can't be made nonblocking (a forwarding
        // must then not use it: it would block an HPX worker)
        bool make_nonblocking(pipe_handle h)
        {
#if defined(HPX_WINDOWS)
            // only a write end: a read end is looked at with PeekNamedPipe
            DWORD mode = PIPE_NOWAIT;
            return ::SetNamedPipeHandleState(h, &mode, nullptr, nullptr) != 0;
#else
            int const flags = ::fcntl(h, F_GETFL);
            return flags != -1 && ::fcntl(h, F_SETFL, flags | O_NONBLOCK) != -1;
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
        if (!::SetHandleInformation(
                h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
        {
            DWORD const error = ::GetLastError();
            HPX_THROW_EXCEPTION(hpx::error::invalid_status, "process::redirect",
                "the child's end of the pipe can't be made inheritable "
                "(SetHandleInformation failed with error {})",
                error);
        }
    }

    child_handle duplicate_child_handle(child_handle process)
    {
        HANDLE copy = nullptr;
        if (!::DuplicateHandle(::GetCurrentProcess(), process,
                ::GetCurrentProcess(), &copy, SYNCHRONIZE, FALSE, 0))
        {
            return nullptr;
        }
        return copy;
    }
#endif

    hpx::future<void> forward_output(
        pipe_handle source, std_stream which, hpx::id_type const& caller)
    {
        // source is closed on every way out, also if the forwarding can't
        // start (and if the guard itself can't be allocated)
        std::shared_ptr<handle_guard> guard;
        try
        {
            guard = std::make_shared<handle_guard>(source);
        }
        catch (...)
        {
            close_pipe_handle(source);
            throw;
        }
#if !defined(HPX_WINDOWS)
        if (!make_nonblocking(source))
        {
            return hpx::make_exceptional_future<void>(HPX_GET_EXCEPTION(
                hpx::error::invalid_status, "process::forward_output",
                "the pipe of the child's output can't be made "
                "nonblocking"));
        }
#endif
        // an error (for instance, the calling locality is gone) ends the
        // forwarding and is reported by its future, so by wait_for_exit
        return hpx::async(hpx::launch::async, [guard, source, which, caller]() {
            backoff wait;
            std::string chunk;
            while (true)
            {
                switch (read_available(source, chunk))
                {
                case read_result::data:
                    // each chunk is written before the next is read, in order
                    hpx::sync<hpx_components_process_write_std_stream_action>(
                        caller, static_cast<int>(which), chunk);
                    wait.reset();
                    break;
                case read_result::none_yet:
                    wait.pause();
                    break;
                case read_result::end:
                    return;
                }
            }
        });
    }

    hpx::future<void> forward_input(
        pipe_handle sink, hpx::id_type const& caller, child_handle child)
    {
        // sink (and the child's handle) are closed on every way out, also
        // if the forwarding can't start (and if the owner itself can't be
        // allocated): the child then sees the end of its input
        std::shared_ptr<input_handles> handles;
        try
        {
            handles = std::make_shared<input_handles>(sink, child);
        }
        catch (...)
        {
            input_handles const owner(sink, child);
            throw;
        }

        if (!make_nonblocking(sink))
        {
            return hpx::make_exceptional_future<void>(HPX_GET_EXCEPTION(
                hpx::error::invalid_status, "process::forward_input",
                "the pipe of the child's input can't be made nonblocking"));
        }

        hpx::post([handles, sink, caller, child]() {
            try
            {
                // the calling locality answers within longest_input_wait,
                // with a line, with none yet, or with the end of its input;
                // a line taken is settled with the next request, or else
                // before the forwarding ends
                bool delivered = false;
                while (!child_gone(sink, child))
                {
                    std::optional<std::string> const line =
                        hpx::sync<hpx_components_process_read_std_input_action>(
                            caller, delivered);
                    delivered = false;
                    if (!line)
                        break;
                    if (line->empty())
                        continue;

                    std::size_t const written = write_all(sink, *line);
                    if (written != line->size())
                    {
                        // the child has gone: what it didn't get is the
                        // calling locality's again, for the next child
                        hpx::sync<
                            hpx_components_process_unread_std_input_action>(
                            caller, line->substr(written));
                        break;
                    }
                    delivered = true;
                }
                if (delivered)
                {
                    hpx::sync<hpx_components_process_unread_std_input_action>(
                        caller, std::string());
                }
            }
            catch (...)    // NOLINT(bugprone-empty-catch)
            {
                // for instance, the calling locality is gone, or the runtime
                // stops: the child sees the end of its input (the pipe is
                // closed)
            }
        });

        // the forwarding has started: nothing to wait for
        return {};
    }
}    // namespace hpx::components::process::detail
