//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <signal.h>
#endif

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <cstdint>
#include <string>
#endif

namespace hpx::threads::coroutines {

    HPX_CORE_EXPORT extern bool attach_debugger_on_sigv;
    HPX_CORE_EXPORT extern bool diagnostics_on_terminate;
    HPX_CORE_EXPORT extern int exception_verbosity;
    HPX_CORE_EXPORT extern std::size_t trace_depth;
#if !defined(HPX_WINDOWS)
    HPX_CORE_EXPORT extern bool register_signal_handler;

    // The build string the signal handlers print, built when they are
    // installed (see hpx::set_error_handlers): building it in a handler may
    // need locks held by the thread that received the signal
    HPX_CORE_EXPORT extern std::string build_string_on_terminate;

    /// Writes \a text to stderr with write(), which, unlike std::cerr, is
    /// safe to use in a signal handler.
    HPX_CORE_EXPORT void write_on_terminate(char const* text) noexcept;

    /// Writes \a value in decimal to stderr, safe to use in a signal
    /// handler.
    HPX_CORE_EXPORT void write_number_on_terminate(
        std::uint64_t value) noexcept;

    /// Writes \a address as 0x and all its hex digits to stderr, safe to use
    /// in a signal handler. Streamed as a char* by std::cerr the address would
    /// be printed as a C string, reading the memory that just faulted.
    HPX_CORE_EXPORT void write_address_on_terminate(
        void const* address) noexcept;

    /// Lets the default action of SIGALRM end the process after a few
    /// seconds, in case printing the diagnostics of a signal handler blocks
    /// (for instance writing to a pipe nobody reads, or in the stack trace).
    HPX_CORE_EXPORT void start_signal_handler_watchdog() noexcept;

    /// Records the id of this locality for the signal handlers to print, as
    /// soon as it is known: they can't ask the runtime for it.
    HPX_CORE_EXPORT void set_locality_id_on_terminate(
        std::uint32_t locality_id) noexcept;

    /// Collects what the signal handlers print, but can't safely find out
    /// themselves (the host name, the stack trace support), called when the
    /// handlers are installed (see hpx::set_error_handlers).
    HPX_CORE_EXPORT void prepare_signal_handlers() noexcept;

    /// Reports the fatal signal \a signum and ends the process with
    /// std::abort. It is called by the signal handlers of the runtime and of
    /// the coroutines and does only what is safe in a signal handler: it may
    /// have interrupted a thread holding any lock (in malloc, in the logging,
    /// in the thread manager), so it neither allocates memory nor takes a
    /// lock, and it only writes to stderr with write().
    ///
    /// With hpx.attach_debugger=exception it first waits for a debugger
    /// (except for SIGINT). With hpx.diagnostics_on_terminate=1 it prints
    /// the signal, what \a info (if not null) tells about it (the faulting
    /// address, or the process that sent it), the locality, the process id
    /// and the host, with \a stack_overflow a note on the stack overflow of a
    /// coroutine and the configuration of the stack sizes, the build string
    /// (hpx.exception_verbosity >= 2) and a stack trace
    /// (hpx.exception_verbosity >= 1, if HPX was built with stack traces).
    [[noreturn]] HPX_CORE_EXPORT void terminate_on_signal(int signum,
        siginfo_t const* info, bool stack_overflow = false) noexcept;
#endif
}    // namespace hpx::threads::coroutines
