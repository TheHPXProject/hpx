//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/coroutines/signal_handler_debugging.hpp>

#include <cstddef>

#if !defined(HPX_WINDOWS)
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

// glibc and macOS have backtrace() and backtrace_symbols_fd(), the only stack
// trace that comes close to being safe in a signal handler (see
// write_stack_trace below)
#if defined(HPX_HAVE_STACKTRACES) && (defined(__GLIBC__) || defined(__APPLE__))
#define HPX_COROUTINES_SIGNAL_HANDLER_BACKTRACE
#include <execinfo.h>
#endif

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#endif

namespace hpx::threads::coroutines {

    bool attach_debugger_on_sigv = false;
    bool diagnostics_on_terminate = true;
    int exception_verbosity = 2;
#if defined(HPX_HAVE_STACKTRACES) && defined(HPX_HAVE_THREAD_BACKTRACE_DEPTH)
    std::size_t trace_depth = HPX_HAVE_THREAD_BACKTRACE_DEPTH;
#else
    std::size_t trace_depth = 0;
#endif
#if !defined(HPX_WINDOWS)
    bool register_signal_handler = true;
    std::string build_string_on_terminate;

    namespace {

        // Everything below may run in a signal handler that interrupted a
        // thread at any point, possibly while it held a lock in malloc, in
        // stdio, in the logging or in the thread manager. It uses only
        // functions that POSIX lists as async-signal-safe (write, getpid,
        // sleep, pause, alarm, signal, pthread_sigmask, strlen, abort),
        // lock-free atomics and data prepared before the signal arrived. The
        // stack trace is the one exception, see write_stack_trace.

        // The id of this locality, set by the distributed runtime once it is
        // known: the handlers can't ask the runtime, it takes locks
        constexpr std::uint32_t invalid_locality_id =
            ~static_cast<std::uint32_t>(0);
        std::atomic<std::uint32_t> locality_id_on_terminate(
            invalid_locality_id);

        // The host name, filled by prepare_signal_handlers. gethostname isn't
        // async-signal-safe on all systems.
        char host_name_on_terminate[256] = {};

#if defined(HPX_COROUTINES_SIGNAL_HANDLER_BACKTRACE)
        // Set once backtrace() was called outside of a signal handler: its
        // first call loads the unwinder (libgcc_s) with dlopen, which
        // allocates memory and takes the loader's lock.
        std::atomic<bool> backtrace_prepared(false);
#endif

        // Set to the thread that reports a fatal signal by that thread: the
        // others wait for it to end the process instead of mixing their output
        // with its own, or of ending the process before it is done.
        std::atomic<pthread_t> reporting_signal_thread{};

        // Set by a thread that received a Ctrl-C while another one reports,
        // before it starts the watchdog. The reporting thread cancels the
        // watchdog before it waits for a debugger, which would cancel the
        // Ctrl-C's alarm as well, so it starts the watchdog again then (see
        // wait_for_debugger()).
        std::atomic<bool> interrupted_while_reporting(false);

        // only lock-free atomics are safe in a signal handler
        static_assert(std::atomic<bool>::is_always_lock_free);
        static_assert(std::atomic<pthread_t>::is_always_lock_free);
        static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

        // The names of the signals the handlers are installed for;
        // strsignal() isn't async-signal-safe (it may build a localized
        // message)
        char const* signal_description(int signum) noexcept
        {
            switch (signum)
            {
            case SIGABRT:
                return "Aborted (SIGABRT)";
            case SIGBUS:
                return "Bus error (SIGBUS)";
            case SIGFPE:
                return "Floating point exception (SIGFPE)";
            case SIGILL:
                return "Illegal instruction (SIGILL)";
            case SIGINT:
                return "Interrupt (SIGINT)";
            case SIGPIPE:
                return "Broken pipe (SIGPIPE)";
            case SIGSEGV:
                return "Segmentation fault (SIGSEGV)";
            case SIGSYS:
                return "Bad system call (SIGSYS)";
            case SIGTERM:
                return "Terminated (SIGTERM)";
            default:
                return nullptr;
            }
        }

        // Whether si_pid of \a info names the process that sent the signal
        bool is_sent_by_process(siginfo_t const* info) noexcept
        {
            switch (info->si_code)
            {
            case SI_USER:
            case SI_QUEUE:
#if defined(SI_TKILL)
            case SI_TKILL:    // Linux: tkill, tgkill, pthread_kill
#endif
                return true;
            default:
                return false;
            }
        }

        // The equivalent of util::attach_debugger, which uses std::cerr and
        // asks asio for the host name
        void wait_for_debugger() noexcept
        {
            // The prompt is written to stderr, which blocks if it is a pipe
            // nobody reads: the watchdog ends the process then, as for the
            // report itself. It is disarmed before the wait, which only ends
            // once a debugger has attached.
            start_signal_handler_watchdog();

            int volatile i = 0;
            write_on_terminate("PID: ");
            write_number_on_terminate(static_cast<std::uint64_t>(::getpid()));
            if (host_name_on_terminate[0] != '\0')
            {
                write_on_terminate(" on ");
                write_on_terminate(host_name_on_terminate);
            }
            write_on_terminate(" ready for attaching debugger. Once attached "
                               "set i = 1 and continue\n");

            // A Ctrl-C that arrived meanwhile has started the watchdog, which
            // the alarm(0) has just cancelled: start it again, so that the
            // Ctrl-C still ends the process. If the Ctrl-C arrives after the
            // check, its own alarm stays armed.
            // relaxed: alarm() is a system call, which orders the flag's
            // store before the Ctrl-C's alarm, and the cancel before this
            // load; the flag publishes no data
            ::alarm(0);
            if (interrupted_while_reporting.load(std::memory_order_relaxed))
            {
                start_signal_handler_watchdog();
            }
            while (i == 0)
            {
                ::sleep(1);
            }
        }

        // A stack trace of the thread running the handler, best effort. Once
        // prepared, backtrace() and backtrace_symbols_fd() don't allocate
        // memory, and backtrace_symbols_fd() writes straight to the file
        // descriptor. The unwinder and dladdr may still take the (recursive)
        // lock of the dynamic loader, which blocks if another thread holds it
        // and never gets to release it: the stack trace comes last and the
        // watchdog ends the process if it blocks. The symbols are not
        // demangled, demangling allocates memory.
        void write_stack_trace() noexcept
        {
#if defined(HPX_COROUTINES_SIGNAL_HANDLER_BACKTRACE)
            // acquire: pairs with the release in prepare_signal_handlers, the
            // unwinder loaded there is visible to this thread
            if (!backtrace_prepared.load(std::memory_order_acquire))
            {
                return;
            }

            constexpr std::size_t max_frames = 128;
            void* frames[max_frames];
            // hpx.trace_depth=0 asks for no stack trace at all
            std::size_t depth = trace_depth;
            if (depth == 0)
                return;
            if (depth > max_frames)
                depth = max_frames;

            int const count = ::backtrace(frames, static_cast<int>(depth));
            if (count <= 0)
            {
                return;
            }

            write_on_terminate("{stack-trace}: ");
            write_number_on_terminate(static_cast<std::uint64_t>(count));
            write_on_terminate(" frames:\n");
            ::backtrace_symbols_fd(frames, count, STDERR_FILENO);
#endif
        }
    }    // namespace

    void write_on_terminate(char const* text) noexcept
    {
        std::size_t size = std::strlen(text);
        while (size != 0)
        {
            ssize_t const written = ::write(STDERR_FILENO, text, size);
            if (written < 0 && errno == EINTR)
            {
                continue;
            }
            if (written <= 0)
            {
                return;
            }
            text += written;
            size -= static_cast<std::size_t>(written);
        }
    }

    void write_number_on_terminate(std::uint64_t value) noexcept
    {
        // the digits are filled in from the end of the buffer
        char buffer[24];
        char* p = buffer + sizeof(buffer) - 1;
        *p = '\0';
        do
        {
            *--p = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        write_on_terminate(p);
    }

    void write_address_on_terminate(void const* address) noexcept
    {
        // 0x, two hex digits per byte of the value, and the terminating 0
        char buffer[2 + 2 * sizeof(std::uintptr_t) + 1] = {'0', 'x'};
        auto value = reinterpret_cast<std::uintptr_t>(address);
        for (std::size_t i = 2 * sizeof(std::uintptr_t); i != 0; --i)
        {
            buffer[1 + i] = "0123456789abcdef"[value & 0xf];
            value >>= 4;
        }
        buffer[sizeof(buffer) - 1] = '\0';
        write_on_terminate(buffer);
    }

    void start_signal_handler_watchdog() noexcept
    {
        // the default action of SIGALRM ends the process; unblock it on the
        // thread running the handler, so that the alarm is delivered even if
        // the application blocks SIGALRM
        ::signal(SIGALRM, SIG_DFL);
        sigset_t alarm_set;
        sigemptyset(&alarm_set);
        sigaddset(&alarm_set, SIGALRM);
        ::pthread_sigmask(SIG_UNBLOCK, &alarm_set, nullptr);
        ::alarm(10);
    }

    void set_locality_id_on_terminate(std::uint32_t locality_id) noexcept
    {
        // relaxed: the id is a value of its own, it publishes no other data
        locality_id_on_terminate.store(locality_id, std::memory_order_relaxed);
    }

    void prepare_signal_handlers() noexcept
    {
        // The host name is filled only once: on a restart of the runtime the
        // handlers of the first start are still installed, and may read it
        // at any time. (A static's initialization runs once, also if the
        // runtime is started concurrently, and the handlers are installed
        // only after it.)
        [[maybe_unused]] static bool const host_name_prepared = [] {
            if (::gethostname(host_name_on_terminate,
                    sizeof(host_name_on_terminate) - 1) != 0)
            {
                host_name_on_terminate[0] = '\0';
            }
            // gethostname doesn't terminate a truncated name on all systems
            host_name_on_terminate[sizeof(host_name_on_terminate) - 1] = '\0';
            return true;
        }();

#if defined(HPX_COROUTINES_SIGNAL_HANDLER_BACKTRACE)
        // load the unwinder now, see backtrace_prepared
        void* frame = nullptr;
        ::backtrace(&frame, 1);
        // release: publishes the loaded unwinder to the handlers, which may
        // run on any thread
        backtrace_prepared.store(true, std::memory_order_release);
#endif
    }

    void terminate_on_signal(
        int signum, siginfo_t const* info, bool stack_overflow) noexcept
    {
        // Block the other signals the handlers are installed for on this
        // thread before anything else, so that none of them enters this
        // function again on the thread that reports. A write to stderr that
        // is a pipe nobody reads then fails with EPIPE instead of raising
        // SIGPIPE. A fault while reporting (SIGSEGV, SIGBUS, ...) is blocked
        // too: the kernel then restores the default action and ends the
        // process. The guard for the reporting thread below is a fallback for
        // systems that deliver such a fault to the handler anyway. SIGALRM
        // stays unblocked for the watchdog.
        sigset_t handled;
        sigemptyset(&handled);
        sigaddset(&handled, SIGINT);
        sigaddset(&handled, SIGBUS);
        sigaddset(&handled, SIGFPE);
        sigaddset(&handled, SIGILL);
        sigaddset(&handled, SIGPIPE);
        sigaddset(&handled, SIGSEGV);
        sigaddset(&handled, SIGSYS);
        ::pthread_sigmask(SIG_BLOCK, &handled, nullptr);

        // Blocking SIGPIPE isn't enough on all systems: macOS raises it for
        // the process, not for the thread that wrote to the broken pipe, so
        // another thread takes it and enters this function again. Ignore it
        // for the whole process instead, which ends here anyway; the writes
        // below then fail with EPIPE. sigaction is async-signal-safe.
        struct sigaction ignore_sigpipe = {};
        ignore_sigpipe.sa_handler = SIG_IGN;
        sigemptyset(&ignore_sigpipe.sa_mask);
        ::sigaction(SIGPIPE, &ignore_sigpipe, nullptr);

        // The first thread that reports a signal records itself here.
        // relaxed: the atomic only picks the thread that reports, it
        // publishes no data
        pthread_t const self = ::pthread_self();
        // Zero-initialized means "no thread reports": no thread has that
        // value on the supported systems. The static_assert above rejects
        // systems where std::atomic<pthread_t> is not lock-free.
        pthread_t expected{};
        if (!reporting_signal_thread.compare_exchange_strong(
                expected, self, std::memory_order_relaxed))
        {
            // Fallback for systems that deliver a fault to the handler again
            // on the reporting thread: restore the default action of signum
            // and raise it again, instead of waiting below for itself
            // forever.
            if (::pthread_equal(expected, self) != 0)
            {
                struct sigaction default_action = {};
                default_action.sa_handler = SIG_DFL;
                sigemptyset(&default_action.sa_mask);
                ::sigaction(signum, &default_action, nullptr);

                sigset_t unblock;
                sigemptyset(&unblock);
                sigaddset(&unblock, signum);
                ::pthread_sigmask(SIG_UNBLOCK, &unblock, nullptr);

                ::kill(::getpid(), signum);
                for (;;)
                {
                    ::pause();
                }
            }

            // Another thread reports a signal already: wait for it to end the
            // process. Its watchdog ends it if it blocks; while it waits for
            // a debugger this thread waits too. A Ctrl-C ends the process
            // within the watchdog's time also if the reporting thread waits
            // for a debugger (if it reports already, its watchdog is
            // restarted). Only the first Ctrl-C starts it: alarm() replaces
            // the alarm that is running, so every further one would postpone
            // the end.
            if (signum == SIGINT)
            {
                // relaxed: see wait_for_debugger()
                if (!interrupted_while_reporting.exchange(
                        true, std::memory_order_relaxed))
                {
                    start_signal_handler_watchdog();
                }
            }
            else
            {
                // The reporting thread blocks SIGINT as well: unblock it
                // here, so that a Ctrl-C reaches this thread while it waits
                sigset_t unblock;
                sigemptyset(&unblock);
                sigaddset(&unblock, SIGINT);
                ::pthread_sigmask(SIG_UNBLOCK, &unblock, nullptr);
            }

            for (;;)
            {
                ::pause();
            }
        }

        // Ctrl-C is no error to debug
        if (attach_debugger_on_sigv && signum != SIGINT)
        {
            wait_for_debugger();
        }

        // Nothing below should block, but a write to a pipe nobody reads
        // does, and so may the stack trace: end the process anyway
        start_signal_handler_watchdog();

        if (diagnostics_on_terminate)
        {
            // what happened, where, first: it is what is needed most and it
            // can't block on anything but the write itself
            write_on_terminate("{what}: ");
            char const* description = signal_description(signum);
            if (description != nullptr)
            {
                write_on_terminate(description);
            }
            else
            {
                write_on_terminate("signal ");
                write_number_on_terminate(static_cast<std::uint64_t>(signum));
            }
            // For a fault the kernel raised, si_addr is the address (even if
            // null). A signal sent with kill, sigqueue or pthread_kill names
            // its sender in si_pid, the only clue for a SIGSEGV or SIGINT
            // that comes from elsewhere. Other sources (timers, ...) give
            // neither.
            if (is_signal_from_fault(info))
            {
                if (signum == SIGSEGV || signum == SIGBUS || signum == SIGILL ||
                    signum == SIGFPE)
                {
                    write_on_terminate(" at address ");
                    write_address_on_terminate(info->si_addr);
                }
            }
            else if (info != nullptr && is_sent_by_process(info))
            {
                write_on_terminate(", sent by process ");
                write_number_on_terminate(
                    static_cast<std::uint64_t>(info->si_pid));
            }
            write_on_terminate("\n");

            std::uint32_t const locality_id =
                locality_id_on_terminate.load(std::memory_order_relaxed);
            if (locality_id != invalid_locality_id)
            {
                write_on_terminate("{locality-id}: ");
                write_number_on_terminate(locality_id);
                write_on_terminate("\n");
            }

            write_on_terminate("{process-id}: ");
            write_number_on_terminate(static_cast<std::uint64_t>(::getpid()));
            write_on_terminate("\n");

            if (host_name_on_terminate[0] != '\0')
            {
                write_on_terminate("{hostname}: ");
                write_on_terminate(host_name_on_terminate);
                write_on_terminate("\n");
            }

            if (stack_overflow)
            {
                write_on_terminate("Stack overflow in coroutine at address ");
                write_address_on_terminate(
                    info != nullptr ? info->si_addr : nullptr);
                write_on_terminate(".\n\n");

                write_on_terminate(
                    "Configure the hpx runtime to allocate a larger coroutine "
                    "stack size.\nUse the hpx.stacks.small_size, "
                    "hpx.stacks.medium_size,\nhpx.stacks.large_size, or "
                    "hpx.stacks.huge_size configuration\nflags to configure "
                    "coroutine stack sizes.\n\n");
            }

            // built in set_error_handlers, reading it doesn't allocate
            if (exception_verbosity >= 2 && !build_string_on_terminate.empty())
            {
                write_on_terminate(build_string_on_terminate.c_str());
                write_on_terminate("\n");
            }

            if (exception_verbosity >= 1)
            {
                write_stack_trace();
            }
        }

        // abort is async-signal-safe; it raises SIGABRT, whose handler
        // (hpx::detail::on_abort) only resets it and aborts again
        std::abort();
    }
#endif
}    // namespace hpx::threads::coroutines
