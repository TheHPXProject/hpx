//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/iostream.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>

#include "child.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <csignal>

#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace hpx_tune {

    namespace {

        constexpr char child_option[] = "--child=";

        using hpx::iostream::file_descriptor;
        using hpx::iostream::file_descriptor_sink;
        using hpx::iostream::file_descriptor_source;

        [[noreturn]] void output_read_failed()
        {
            throw std::runtime_error(
                "hpx_tune: reading a child's output failed");
        }

        // what is in the pipe: up to size bytes, 0 at its end, or -1 if
        // nothing came for a while (100 ms on POSIX systems, 10 ms on
        // Windows), so that the caller can decide whether to go on waiting;
        // throws if reading fails
        std::ptrdiff_t read_some(
            file_descriptor_source const& out, char* buffer, std::size_t size)
        {
#if defined(_WIN32)
            HANDLE const h = out.handle();
            DWORD available = 0;
            if (!::PeekNamedPipe(h, nullptr, 0, nullptr, &available, nullptr))
            {
                if (::GetLastError() == ERROR_BROKEN_PIPE)
                    return 0;    // the writers are gone
                output_read_failed();
            }
            if (available == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                return -1;
            }
            DWORD n = 0;
            DWORD const wanted =
                (std::min) (available, static_cast<DWORD>(size));
            if (!::ReadFile(h, buffer, wanted, &n, nullptr))
            {
                if (::GetLastError() == ERROR_BROKEN_PIPE)
                    return 0;
                output_read_failed();
            }
            return static_cast<std::ptrdiff_t>(n);
#else
            pollfd p{out.handle(), POLLIN, 0};
            int const ready = ::poll(&p, 1, 100);
            if (ready == 0 || (ready == -1 && errno == EINTR))
                return -1;
            if (ready == -1)
                output_read_failed();
            ssize_t n;
            do
            {
                // bounded by the buffer's size
                n = ::read(p.fd, buffer, size);    // flawfinder: ignore
            } while (n == -1 && errno == EINTR);
            if (n < 0)
                output_read_failed();
            return static_cast<std::ptrdiff_t>(n);    // 0 at the end
#endif
        }

        // The lines of a child's standard output that start with the area's
        // prefix, without it (a last line without its line end is dropped),
        // until the end of the pipe, or until give_up says so (a process that
        // left the child's process group may keep the pipe open after the
        // child was stopped). After give_up what is in the pipe is still
        // taken, up to its end if that comes now, and complete says whether
        // the end was reached.
        std::vector<std::string> collect_lines(
            file_descriptor_source const& out, std::string const& area,
            std::function<void(std::string const&)> const& on_line,
            std::function<bool()> const& give_up, bool& complete)
        {
            std::string const prefix = child_line_prefix(area);
            std::vector<std::string> lines;
            std::string line;

            auto const take_line = [&]() {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                std::string::size_type const at = line.find(prefix);
                if (at != std::string::npos)
                {
                    lines.push_back(line.substr(at + prefix.size()));
                    if (on_line)
                        on_line(lines.back());
                }
                line.clear();
            };

            // after give_up: the reads that may still take what is in the
            // pipe, and those that may find nothing before its end shows
            // (bounded, as a process that left the group may go on writing)
            int reads_left = 64;
            int quiet_reads_left = 3;

            char buffer[4096];
            complete = false;
            while (true)
            {
                // also checked while data comes: a process that left the
                // child's process group may go on writing
                bool const giving_up = give_up();
                std::ptrdiff_t const n = read_some(out, buffer, sizeof(buffer));
                if (n == 0)
                {
                    complete = true;
                    break;
                }
                if (n < 0)
                {
                    if (giving_up && --quiet_reads_left == 0)
                        break;
                    continue;
                }
                for (std::ptrdiff_t i = 0; i != n; ++i)
                {
                    if (buffer[i] == '\n')
                        take_line();
                    else
                        line += buffer[i];
                }
                if (giving_up && --reads_left == 0)
                    break;
            }
            return lines;
        }

        [[noreturn]] void cannot_start(
            std::string const& area, std::string const& program)
        {
            throw std::runtime_error("hpx_tune: can't start the child of the " +
                area + " area: " + program);
        }

#if !defined(_WIN32)
        // A program without a directory is looked for as execvp(3) and
        // posix_spawnp(3) do: in the entries of the PATH in their order (an
        // empty entry is the working directory), or of the system's default
        // search path if PATH isn't set. The first executable regular file
        // is taken; none found is the empty string (it isn't started).
        std::string find_program(std::string const& program)
        {
            if (program.find('/') != std::string::npos)
                return program;

            std::string path;
            if (char const* const env_path = ::getenv("PATH"))
            {
                path = env_path;    // also an empty one (one empty entry)
            }
            else
            {
                std::size_t const size = ::confstr(_CS_PATH, nullptr, 0);
                if (size > 1)
                {
                    path.resize(size);
                    ::confstr(_CS_PATH, path.data(), size);
                    path.resize(size - 1);
                }
                else
                {
                    path = "/bin:/usr/bin";
                }
            }

            for (std::size_t begin = 0;;)
            {
                std::size_t const end = path.find(':', begin);
                // (the last entry: npos - begin, the rest of the string)
                std::string const dir = path.substr(begin, end - begin);
                // in the working directory: ./program, so that execve(2)
                // takes it from there too
                std::string const candidate =
                    (dir.empty() ? std::string(".") : dir) + "/" + program;
                struct stat info;
                if (::stat(candidate.c_str(), &info) == 0 &&
                    S_ISREG(info.st_mode) &&
                    ::access(candidate.c_str(), X_OK) == 0)
                {
                    return candidate;
                }
                if (end == std::string::npos)
                    break;
                begin = end + 1;
            }
            return {};
        }
#endif

        // the exit code of a child that ran out of time (as with the timeout
        // command)
        constexpr int timed_out_exit_code = 124;

#if !defined(_WIN32)
        // The process groups of the children that run with a time limit. A
        // SIGINT (Ctrl-C at the terminal), SIGTERM or SIGHUP that ends the
        // tool is passed on to them, as they would get it without a group
        // of their own: the watchdog that stops them at the limit ends with
        // the tool.
        constexpr std::size_t max_running_groups = 16;
        std::atomic<pid_t> running_groups[max_running_groups] = {};
        static_assert(std::atomic<pid_t>::is_always_lock_free);

        // (async-signal-safe: lock-free atomics, kill)
        void pass_on_to_children(int sig)
        {
            for (std::atomic<pid_t>& group : running_groups)
            {
                pid_t const pgid = group.load();
                if (pgid > 0)
                    ::kill(-pgid, sig);
            }
            // the signal's default action (SA_RESETHAND has restored it)
            ::kill(::getpid(), sig);
        }

        // where the tool has these signals at their default action (an
        // ignored one stays ignored)
        void pass_signals_on_to_children()
        {
            static std::once_flag once;
            std::call_once(once, [] {
                for (int const sig : {SIGINT, SIGTERM, SIGHUP})
                {
                    struct sigaction current = {};
                    if (::sigaction(sig, nullptr, &current) != 0 ||
                        current.sa_handler != SIG_DFL)
                    {
                        continue;
                    }
                    struct sigaction pass_on = {};
                    pass_on.sa_handler = &pass_on_to_children;
                    sigemptyset(&pass_on.sa_mask);
                    pass_on.sa_flags = SA_RESETHAND;
                    ::sigaction(sig, &pass_on, nullptr);
                }
            });
        }
#endif

        // A child and everything it starts, so that all of it can be stopped
        // at once: on POSIX systems the child leads a process group of its
        // own, on Windows it runs in a job object (it starts suspended and
        // is resumed once it is in the job, so that nothing it starts can
        // escape). Only if it is enabled: otherwise the child stays in this
        // process's group, where a Ctrl-C at the terminal reaches it.
        class process_tree
        {
        public:
            explicit process_tree(bool enabled)
              : enabled_(enabled)
#if defined(_WIN32)
              , job_(enabled ? ::CreateJobObjectW(nullptr, nullptr) : nullptr)
#endif
            {
#if !defined(_WIN32)
                if (enabled_)
                    pass_signals_on_to_children();
#endif
            }

            process_tree(process_tree const&) = delete;
            process_tree& operator=(process_tree const&) = delete;

#if defined(_WIN32)
            ~process_tree()
            {
                if (job_ != nullptr)
                    ::CloseHandle(job_);
            }

            // the initializers of hpx::process::execute that put the child
            // into the job
            auto setup() const
            {
                return hpx::process::on_CreateProcess_setup(
                    [job = job_](auto& e) {
                        if (job != nullptr)
                            e.creation_flags |= CREATE_SUSPENDED;
                    });
            }

            // a child that can't be put into the job (a job the tool runs in
            // may forbid it) is ended before it runs: what it starts
            // couldn't be stopped
            auto started()
            {
                return hpx::process::on_CreateProcess_success([this](auto& e) {
                    if (job_ == nullptr)
                        return;
                    // a child that can't be put into the job or can't be
                    // resumed is ended (and the launch fails)
                    if (!::AssignProcessToJobObject(
                            job_, e.proc_info.hProcess) ||
                        ::ResumeThread(e.proc_info.hThread) == DWORD(-1))
                    {
                        not_contained_ = true;
                        ::TerminateProcess(e.proc_info.hProcess, 1);
                    }
                });
            }

            // whether a child can be started under it (a job could be had,
            // if one is needed)
            bool ready() const
            {
                return !enabled_ || job_ != nullptr;
            }

            // whether the child was ended because it couldn't be put into
            // the job
            bool not_contained() const
            {
                return not_contained_;
            }

            // stops the child and everything it started (the child alone
            // without a job)
            void stop(hpx::process::child const& child) const
            {
                if (job_ != nullptr)
                    ::TerminateJobObject(job_, timed_out_exit_code);
                else
                    ::TerminateProcess(
                        child.process_handle(), timed_out_exit_code);
            }

            // whether nothing of it runs any more (a job's processes end
            // shortly after it was terminated; without a job only the child
            // was stopped, and the wait for it tells)
            bool stopped_all() const
            {
                if (job_ == nullptr)
                    return true;
                JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info = {};
                return !::QueryInformationJobObject(job_,
                           JobObjectBasicAccountingInformation, &info,
                           sizeof(info), nullptr) ||
                    info.ActiveProcesses == 0;
            }

            // a terminated job ends all of its processes
            void kill(hpx::process::child const&) const {}
#else
            // The initializers of hpx::process::execute that make the child
            // the leader of a process group (both the child and the parent
            // set it, so that it is set before either goes on). That group
            // is in the background of the tool's terminal, if it has one,
            // where reading the terminal stops a process (SIGTTIN), and so
            // does writing to it if the terminal says so (tostop, SIGTTOU):
            // the child reads /dev/null instead of a terminal, and ignores
            // SIGTTOU (as what it starts does), so that it writes to the
            // terminal as it would in the foreground. (Only async-signal-safe
            // calls: this runs between fork and exec.)
            auto setup() const
            {
                return hpx::process::on_exec_setup([enabled = enabled_](auto&) {
                    if (!enabled)
                        return;
                    ::setpgid(0, 0);
                    if (::isatty(STDIN_FILENO))
                    {
                        int const fd = ::open("/dev/null", O_RDONLY);
                        if (fd > STDIN_FILENO)
                        {
                            ::dup2(fd, STDIN_FILENO);
                            ::close(fd);
                        }
                    }
                    struct sigaction ignore = {};
                    ignore.sa_handler = SIG_IGN;
                    ::sigemptyset(&ignore.sa_mask);
                    ::sigaction(SIGTTOU, &ignore, nullptr);
                });
            }

            ~process_tree()
            {
                if (slot_ != nullptr)
                    slot_->store(0);
            }

            auto started()
            {
                return hpx::process::on_fork_success([this](auto& e) {
                    if (!enabled_)
                        return;
                    pid_ = e.child_pid;
                    ::setpgid(pid_, pid_);
                    // a signal that ends the tool reaches the group
                    for (std::atomic<pid_t>& group : running_groups)
                    {
                        pid_t none = 0;
                        if (group.compare_exchange_strong(none, pid_))
                        {
                            slot_ = &group;
                            break;
                        }
                    }
                });
            }

            bool ready() const
            {
                return true;
            }

            bool not_contained() const
            {
                return false;
            }

            // SIGTERM to the child's process group (to the child alone if
            // there is no group)
            void stop(hpx::process::child const& child) const
            {
                signal(child, SIGTERM);
            }

            // whether nothing of the group runs any longer (a child that
            // has exited but hasn't been waited for yet still counts)
            bool stopped_all() const
            {
                return pid_ <= 0 || (::kill(-pid_, 0) == -1 && errno == ESRCH);
            }

            // SIGKILL to the child's process group (to the child alone if
            // there is no group)
            void kill(hpx::process::child const& child) const
            {
                signal(child, SIGKILL);
            }

        private:
            // The group's id is the child's pid. Neither can be reused while
            // the child hasn't been reaped (run reaps it only after the
            // watchdog is done) or anything of the group runs, so a group
            // that is gone isn't replaced by the child's pid alone: that may
            // have been reaped.
            void signal(hpx::process::child const& child, int sig) const
            {
                if (pid_ > 0)
                    ::kill(-pid_, sig);
                else
                    ::kill(child.pid, sig);
            }
#endif

        private:
            bool enabled_;
#if defined(_WIN32)
            HANDLE job_;
            bool not_contained_ = false;
#else
            pid_t pid_ = -1;
            std::atomic<pid_t>* slot_ = nullptr;
#endif
        };

        // Waits until the child has ended, also where it closed its output
        // and goes on running (the watchdog stops it at its limit), without
        // collecting its exit: on POSIX systems its pid (and the id of its
        // process group) can't be reused until it is collected; on Windows
        // the child's handle keeps its id. A failure is left to the wait
        // that collects it.
        void wait_for_end(hpx::process::child const& child)
        {
#if defined(_WIN32)
            ::WaitForSingleObject(child.process_handle(), INFINITE);
#else
            siginfo_t info{};
            while (::waitid(P_PID, static_cast<id_t>(child.pid), &info,
                       WEXITED | WNOWAIT) == -1 &&
                errno == EINTR)
            {
            }
#endif
        }

        // Stops a child (and everything it started) once it has run longer
        // than its time limit, from a thread of its own (the tool's process
        // doesn't run the HPX runtime): anything that still runs 10 seconds
        // after that is killed (as with timeout -k 10). The destructor waits
        // for the thread.
        class watchdog
        {
        public:
            watchdog(process_tree& tree, hpx::process::child const& child,
                std::chrono::seconds time_limit)
            {
                if (time_limit.count() <= 0)
                    return;

                // a limit of more than ten years is none in practice (and
                // longer ones would overflow the clock's time points)
                auto const limit = (std::min) (time_limit,
                    std::chrono::seconds(std::chrono::hours(24 * 365 * 10)));
                thread_ = std::thread([this, &tree, &child, limit]() {
                    {
                        std::unique_lock<std::mutex> lock(mtx_);
                        if (cv_.wait_for(lock, limit, [this] { return done_; }))
                        {
                            return;
                        }
                        timed_out_ = true;
                    }
                    tree.stop(child);

                    // The grace period ends early once the output has been
                    // collected and the child has ended (finish): what is left
                    // of the group then are processes that closed their
                    // output, or exited ones nobody has reaped yet (in a
                    // container whose first process doesn't reap them),
                    // and the SIGKILL below ends the former at once.
                    constexpr auto grace = std::chrono::seconds(10);
                    constexpr auto poll = std::chrono::milliseconds(100);
                    for (auto waited = std::chrono::milliseconds(0);
                        waited < grace && !tree.stopped_all(); waited += poll)
                    {
                        std::unique_lock<std::mutex> lock(mtx_);
                        if (cv_.wait_for(lock, poll, [this] { return done_; }))
                            break;
                    }
                    if (!tree.stopped_all())
                        tree.kill(child);

                    // what still holds the pipe left the process group:
                    // the output is taken as it is
                    gave_up_ = true;
                });
            }

            // whether the collection of the output may end without the end
            // of the pipe (the child was stopped, and the grace period is
            // over)
            bool gave_up() const noexcept
            {
                return gave_up_;
            }

            watchdog(watchdog const&) = delete;
            watchdog& operator=(watchdog const&) = delete;

            ~watchdog()
            {
                finish();
            }

            // the child has ended: no more stopping, except what a stop
            // already started; true if it ran out of time
            bool finish()
            {
                {
                    std::lock_guard<std::mutex> lock(mtx_);
                    done_ = true;
                }
                cv_.notify_one();
                if (thread_.joinable())
                    thread_.join();
                return timed_out_;
            }

        private:
            std::mutex mtx_;
            std::condition_variable cv_;
            bool done_ = false;
            bool timed_out_ = false;
            std::atomic<bool> gave_up_{false};
            std::thread thread_;
        };

        // Starts the program exe with the given command line (an initializer
        // of hpx::process::execute) and the further initializers, collects
        // the prefixed lines of its standard output and waits for it, at
        // most for the time limit (zero or less: no limit). Its standard
        // error is the parent's.
        template <typename CommandLine, typename... Initializers>
        child_output run(std::string const& exe,
            CommandLine const& command_line, std::string const& area,
            std::function<void(std::string const&)> const& on_line,
            std::string const& what, std::chrono::seconds time_limit,
            Initializers const&... initializers)
        {
            process_tree tree(time_limit.count() > 0);
            if (!tree.ready())
            {
                throw std::runtime_error("hpx_tune: can't start the child of "
                                         "the " +
                    area + " area with a time limit (no job object): " + what);
            }

            hpx::process::pipe out = hpx::process::create_pipe();
            // this process's end of the pipe, closed on every way out
            file_descriptor_source const output_end(
                out.source, file_descriptor::flags::close_handle);
            std::optional<hpx::process::child> child;
            {
                // the child's end of the pipe, closed here once it has it
                file_descriptor_sink const child_out(
                    out.sink, file_descriptor::flags::close_handle);
                try
                {
                    child.emplace(
                        hpx::process::execute(hpx::process::run_exe(exe),
                            command_line, initializers...,
                            hpx::process::bind_stdout(child_out),
                            // the child gets this process's environment (on
                            // POSIX systems it has none otherwise: no PATH, no
                            // LD_LIBRARY_PATH, no SLURM_ variables)
                            hpx::process::inherit_env(), tree.setup(),
                            tree.started(), hpx::process::throw_on_error()));
                }
                catch (std::exception const&)
                {
                    cannot_start(area, what);
                }
            }

            // waits for the child, for as long as it runs (the watchdog, if
            // any, ends it at its limit), on every way out: a child already
            // ended by a failure is reaped. None if its exit can't be
            // collected.
            auto const wait_for_child = [&]() -> std::optional<int> {
                hpx::error_code ec(hpx::throwmode::lightweight);
                int const code = hpx::process::wait_for_exit(*child, ec);
                if (ec)
                    return std::nullopt;
                return code;
            };

            if (tree.not_contained())
            {
                wait_for_child();
                throw std::runtime_error("hpx_tune: the child of the " + area +
                    " area can't be put into a job object for its time "
                    "limit: " +
                    what);
            }

            child_output output;
            try
            {
                watchdog guard(tree, *child, time_limit);
                output.lines = collect_lines(
                    output_end, area, on_line,
                    [&guard]() { return guard.gave_up(); },
                    output.output_complete);

                // The watchdog is done before the child is reaped: until then
                // the child's pid (and its group's id) can't be another
                // process's, so the watchdog never signals one.
                wait_for_end(*child);
                output.timed_out = guard.finish();

                // on POSIX systems a child ended by a signal exits with 128 +
                // the signal's number
                std::optional<int> const code = wait_for_child();
                output.exit_code = code ? *code : -1;
            }
            catch (...)
            {
                // the supervision failed: the child is stopped and reaped
                tree.stop(*child);
                tree.kill(*child);
                wait_for_child();
                throw;
            }

            if (output.timed_out)
                output.exit_code = timed_out_exit_code;
            return output;
        }
    }    // namespace

    std::string child_area(int argc, char* argv[])
    {
        constexpr std::size_t length = sizeof(child_option) - 1;
        for (int i = 1; i < argc; ++i)
        {
            std::string const arg = argv[i];
            if (arg.compare(0, length, child_option) == 0)
                return arg.substr(length, arg.find(':') - length);
        }
        return {};
    }

    std::string child_line_prefix(std::string const& area)
    {
        return "hpx_tune_" + area + ":";
    }

    std::string in_quotes(std::string const& text)
    {
        return '"' + text + '"';
    }

    std::string replace_all(
        std::string text, std::string const& what, std::string const& with)
    {
        for (std::size_t pos = text.find(what); pos != std::string::npos;
            pos = text.find(what, pos + with.size()))
        {
            text.replace(pos, what.size(), with);
        }
        return text;
    }

    child_output run_command(std::string const& command,
        std::string const& area,
        std::function<void(std::string const&)> const& on_line,
        std::chrono::seconds time_limit)
    {
        std::string const shell =
            hpx::filesystem::to_string(hpx::process::shell_path());
#if defined(_WIN32)
        // cmd.exe /s /c "..." runs what is between the first and the last
        // quote as it is
        return run(shell,
            hpx::process::set_cmd_line("cmd.exe /s /c " + in_quotes(command)),
            area, on_line, command, time_limit);
#else
        std::vector<std::string> const args = {"sh", "-c", command};
        return run(shell, hpx::process::set_args(args), area, on_line, command,
            time_limit);
#endif
    }

    child_output run_program(std::vector<std::string> const& argv,
        std::string const& area,
        std::function<void(std::string const&)> const& on_line,
        std::chrono::seconds time_limit)
    {
        if (argv.empty())
            cannot_start(area, "(no program)");
#if defined(_WIN32)
        // The program is left to CreateProcess, as it reads the first word
        // of the command line: a name with a directory is that file (with
        // .exe appended if it has no extension), a bare name is searched
        // for in its order (the application's directory, the current one,
        // the system directories, then the PATH), also if the PATH has a
        // program of that name. It does neither for an application name,
        // which set_args and run_exe set, so the name is taken back after
        // them.
        return run(argv.front(), hpx::process::set_args(argv), area, on_line,
            argv.front(), time_limit,
            hpx::process::on_CreateProcess_setup(
                [](auto& e) { e.exe = nullptr; }));
#else
        // a bare name that isn't found isn't started (as with execvp, also
        // if the working directory has a file of that name)
        std::string const program = find_program(argv.front());
        if (program.empty())
            cannot_start(area, argv.front());
        return run(program, hpx::process::set_args(argv), area, on_line,
            argv.front(), time_limit);
#endif
    }

    std::vector<std::string> child_arguments(
        std::string const& area, std::vector<std::string> const& args)
    {
        std::vector<std::string> argv = {
            hpx::util::get_executable_filename(), child_option + area};
        argv.insert(argv.end(), args.begin(), args.end());
        return argv;
    }

    std::string child_command(
        std::string const& area, std::vector<std::string> const& args)
    {
        std::vector<std::string> const argv = child_arguments(area, args);
        std::string command = in_quotes(argv[0]);
        for (std::size_t i = 1; i != argv.size(); ++i)
            command += " " + in_quotes(argv[i]);
        return command;
    }

    std::vector<std::string> run_child(std::string const& area,
        std::vector<std::string> const& args,
        std::function<void(std::string const&)> const& on_line)
    {
        child_output output =
            run_program(child_arguments(area, args), area, on_line);
        if (output.exit_code != 0)
        {
            throw std::runtime_error("hpx_tune: the child of the " + area +
                " area exited with " + std::to_string(output.exit_code));
        }
        return HPX_MOVE(output.lines);
    }
}    // namespace hpx_tune
