//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The handlers of fatal signals (SIGSEGV and friends) must end the process
// promptly, whatever the threads of the process do when the signal arrives.
// They used to print a stack trace with hpx::util::trace and to log the
// threads of the runtime, which allocate memory and take locks: a signal that
// arrived while its thread held the lock of the allocator made the handler
// wait for that lock forever (only a 10 second watchdog ended the process).
//
// Each case runs the runtime in a child process, the parent checks that the
// child ends within a few seconds with SIGABRT (the handlers end the process
// with std::abort), and that it reported the signal: a fault with the address
// it happened at, a signal another thread or process sent with the process
// that sent it.

#include <hpx/init.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

    enum class fault_kind
    {
        // a null pointer write in an HPX thread
        hpx_thread,
        // a null pointer write in a thread the runtime doesn't know
        os_thread,
        // a SIGSEGV sent to a thread that allocates memory in a loop: it
        // arrives while the thread holds the lock of the allocator most of
        // the time, the way a fault inside malloc (on a corrupted heap) does
        signal_in_malloc,
        // a SIGSEGV sent to the process with kill: no fault happened, so the
        // handler has to name the sender instead of a fault address (on
        // macOS the code of a signal sent with kill, SI_USER, is positive,
        // like the codes of the faults)
        sent_with_kill,
        second_thread_fault,
        reporter_fault
    };

    char const* name(fault_kind kind)
    {
        switch (kind)
        {
        case fault_kind::hpx_thread:
            return "null pointer write in an HPX thread";
        case fault_kind::os_thread:
            return "null pointer write in an OS thread";
        case fault_kind::signal_in_malloc:
            return "SIGSEGV while allocating memory";
        case fault_kind::sent_with_kill:
            return "SIGSEGV sent with kill";
        case fault_kind::second_thread_fault:
            return "same signal on a second thread";
        case fault_kind::reporter_fault:
            return "same signal on the reporting thread";
        }
        return "unknown";
    }

    // set before fork, read by the child
    fault_kind kind_of_fault = fault_kind::hpx_thread;

    // how long the parent waits for a child to end. The handler should end
    // it in well under a second; the old one hung until its watchdog fired
    // after 10 seconds.
    constexpr auto child_timeout = std::chrono::seconds(5);

    [[noreturn]] void write_to_null_pointer()
    {
        // read the pointer through a volatile, the compiler would replace a
        // store through a known null pointer with a trap instruction (SIGILL);
        // store through a volatile, the store would be removed as dead, as
        // the process aborts next
        int volatile* volatile pointer = nullptr;
        *pointer = 42;
        std::abort();    // not reached
    }

    // Keeps the allocator and stdio busy, and with them their locks, while
    // the fault happens in another thread: the handler of the old runtime
    // allocated memory itself.
    void keep_busy(std::atomic<bool> const& stop)
    {
        std::FILE* devnull = std::fopen("/dev/null", "w");
        std::size_t size = 2000;
        while (!stop.load(std::memory_order_relaxed))
        {
            void* p = std::malloc(size);
            if (devnull != nullptr)
                std::fprintf(devnull, "%p %zu\n", p, size);
            std::free(p);
            size = size < 60000 ? size + 1000 : 2000;
        }
        if (devnull != nullptr)
            std::fclose(devnull);
    }

    // Allocates memory with sizes the allocator can't serve from a per-thread
    // cache, so that most of the time is spent holding the lock of its arena
    void allocate_forever(std::atomic<bool>& running)
    {
        std::vector<void*> blocks(64, nullptr);
        std::size_t i = 0;
        // relaxed: only says that the loop started, publishes no data
        running.store(true, std::memory_order_relaxed);
        for (;;)
        {
            std::size_t const slot = i % blocks.size();
            std::free(blocks[slot]);
            blocks[slot] = std::malloc(2048 + (i * 4099) % 60000);
            ++i;
        }
    }

    // SIGUSR1 interrupts the second thread. Its SIGFPE is unblocked in
    // normal execution and blocked while it waits in the fatal handler.
    void check_waiter_mask(int)
    {
        sigset_t mask;
        if (::pthread_sigmask(SIG_BLOCK, nullptr, &mask) == 0 &&
            sigismember(&mask, SIGFPE) == 1)
        {
            ::_exit(EXIT_SUCCESS);
        }
    }

    [[noreturn]] void second_fault(bool on_reporter)
    {
        int prompt[2];
        if (::pipe(prompt) != 0 || ::dup2(prompt[1], STDERR_FILENO) < 0)
            ::_exit(EXIT_FAILURE);
        ::close(prompt[1]);
        struct sigaction action = {};
        action.sa_handler = &check_waiter_mask;
        sigemptyset(&action.sa_mask);
        if (::sigaction(SIGUSR1, &action, nullptr) != 0)
            ::_exit(EXIT_FAILURE);
        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, SIGFPE);
        sigaddset(&signals, SIGUSR1);
        ::pthread_sigmask(SIG_UNBLOCK, &signals, nullptr);

        // Keep the first reporter in its debugger wait. The prompt tells
        // us deterministically that it has entered the fatal handler.
        hpx::threads::coroutines::attach_debugger_on_sigv = true;
        std::thread reporter([] { ::raise(SIGFPE); });
        std::string message;
        while (
            message.find("ready for attaching debugger") == std::string::npos)
        {
            char buffer[128];
            auto const n = ::read(prompt[0], buffer, sizeof(buffer));
            if (n <= 0)
                ::_exit(EXIT_FAILURE);
            message.append(buffer, static_cast<std::size_t>(n));
        }

        if (on_reporter)
        {
            ::pthread_kill(reporter.native_handle(), SIGFPE);
            reporter.join();
            ::_exit(EXIT_FAILURE);
        }

        std::thread waiter([] { ::raise(SIGFPE); });
        for (;;)
        {
            ::pthread_kill(waiter.native_handle(), SIGUSR1);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    int hpx_main()
    {
        if (kind_of_fault == fault_kind::second_thread_fault ||
            kind_of_fault == fault_kind::reporter_fault)
        {
            second_fault(kind_of_fault == fault_kind::reporter_fault);
        }
        std::atomic<bool> stop(false);
        std::vector<std::thread> busy;
        for (int i = 0; i != 2; ++i)
        {
            busy.emplace_back([&stop] { keep_busy(stop); });
        }

        // some HPX work as well, keeping the scheduler busy
        std::vector<hpx::future<void>> work;
        for (int i = 0; i != 16; ++i)
        {
            work.push_back(hpx::async([&stop] {
                while (!stop.load(std::memory_order_relaxed))
                    hpx::this_thread::yield();
            }));
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        switch (kind_of_fault)
        {
        case fault_kind::second_thread_fault:
        case fault_kind::reporter_fault:
            std::abort();    // handled above
        case fault_kind::hpx_thread:
            hpx::async(&write_to_null_pointer).get();
            break;

        case fault_kind::os_thread:
            std::thread(&write_to_null_pointer).join();
            break;

        case fault_kind::signal_in_malloc:
        {
            std::atomic<bool> running(false);
            std::thread victim([&running] { allocate_forever(running); });
            while (!running.load(std::memory_order_relaxed))
                std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            pthread_kill(victim.native_handle(), SIGSEGV);
            victim.join();    // never returns
            break;
        }

        case fault_kind::sent_with_kill:
            // Sent to the process, not to a thread: any thread that doesn't
            // block SIGSEGV handles it. This one waits for the handler to
            // end the process.
            kill(getpid(), SIGSEGV);
            for (;;)
                std::this_thread::sleep_for(std::chrono::seconds(1));
        }

        // not reached: the process ends in the signal handler
        stop.store(true, std::memory_order_relaxed);
        for (auto& t : busy)
            t.join();
        hpx::wait_all(work);
        return hpx::local::finalize();
    }

    // The line the handler starts its report with, up to where it names the
    // origin of the signal
    constexpr char what_segv[] = "{what}: Segmentation fault (SIGSEGV)";

    // Checks that the report of the child names where the signal came from:
    // the address of a fault (a write to the null pointer here), or the
    // process that sent the signal.
    void check_origin(
        fault_kind kind, std::string const& output, pid_t const child)
    {
        // the handler writes an address as 0x and all of its hex digits
        std::string const null_address =
            "0x" + std::string(2 * sizeof(std::uintptr_t), '0');
        std::string const at_null =
            std::string(what_segv) + " at address " + null_address + "\n";

        // the child sent the signals to itself
        std::string const sent_by = std::string(what_segv) +
            ", sent by process " + std::to_string(child) + "\n";

        [[maybe_unused]] bool const reports_address =
            output.find(std::string(what_segv) + " at address") !=
            std::string::npos;
        bool const reports_sender =
            output.find(std::string(what_segv) + ", sent by process") !=
            std::string::npos;

        switch (kind)
        {
        case fault_kind::second_thread_fault:
        case fault_kind::reporter_fault:
            return;
        case fault_kind::hpx_thread:
        case fault_kind::os_thread:
            // a fault the kernel raised, at address 0
            HPX_TEST_MSG(output.find(at_null) != std::string::npos, name(kind));
            HPX_TEST_MSG(!reports_sender, name(kind));
            break;

        case fault_kind::sent_with_kill:
        case fault_kind::signal_in_malloc:
#if defined(__linux__)
            // Sent with kill or pthread_kill: no fault happened, an address
            // would be meaningless. Linux names the sender of a signal sent
            // with kill (SI_USER), and of one sent with tkill or tgkill as
            // well (SI_TKILL).
            HPX_TEST_MSG(!reports_address, name(kind));
            HPX_TEST_MSG(output.find(sent_by) != std::string::npos, name(kind));
#else
            // Not every system tells a SIGSEGV that was sent from one that a
            // fault raised: on macOS, a SIGSEGV sent with kill (which POSIX
            // says should arrive with SI_USER) or with pthread_kill arrives
            // with a fault code and a null si_addr, so the handler can only
            // report it as a fault at address 0. If the handler names a
            // sender, it has to be the right one.
            HPX_TEST_MSG(
                !reports_sender || output.find(sent_by) != std::string::npos,
                name(kind));
#endif
            break;
        }
    }

    // Runs the runtime in a child process that faults, and checks that the
    // child ends in time with SIGABRT after reporting the signal. With
    // broken_stderr the parent closes its end of the pipe the child writes
    // its diagnostics to: the writes of the handler fail (and would raise
    // SIGPIPE), the child must end all the same.
    void run_child(
        fault_kind kind, int argc, char* argv[], bool broken_stderr = false)
    {
        int fds[2];
        HPX_TEST_EQ(pipe(fds), 0);

        kind_of_fault = kind;
        pid_t const child = fork();
        HPX_TEST(child >= 0);
        if (child == 0)
        {
            // the diagnostics of the handler go to the parent
            close(fds[0]);
            dup2(fds[1], STDERR_FILENO);
            close(fds[1]);

            rlimit const limit{0, 0};
            if (setrlimit(RLIMIT_CORE, &limit) != 0)
                std::_Exit(EXIT_FAILURE);

            hpx::local::init_params const params;
            std::_Exit(hpx::local::init(hpx_main, argc, argv, params));
        }
        close(fds[1]);
        if (broken_stderr)
        {
            // the child faults only after 100 ms, long after this
            close(fds[0]);
            fds[0] = -1;    // ignored by poll below
        }

        // Collect the output of the child until it ends or the time is up.
        // Read all the time: a full pipe would block the child in write().
        std::string output;
        int status = 0;
        bool ended = false;
        auto const deadline = std::chrono::steady_clock::now() + child_timeout;
        auto const start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() < deadline)
        {
            pollfd pfd{fds[0], POLLIN, 0};
            if (poll(&pfd, 1, 50) > 0)
            {
                char buffer[4096];
                ssize_t const n = read(fds[0], buffer, sizeof(buffer));
                if (n > 0)
                    output.append(buffer, static_cast<std::size_t>(n));
            }
            if (waitpid(child, &status, WNOHANG) == child)
            {
                ended = true;
                break;
            }
        }
        auto const elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start)
                .count();

        if (!ended)
        {
            kill(child, SIGKILL);
            waitpid(child, &status, 0);
        }

        // whatever is left in the pipe
        if (!broken_stderr)
        {
            char buffer[4096];
            ssize_t n = 0;
            while ((n = read(fds[0], buffer, sizeof(buffer))) > 0)
                output.append(buffer, static_cast<std::size_t>(n));
            close(fds[0]);
        }

        std::printf("%s%s: %s after %lld ms, %s %d\n", name(kind),
            broken_stderr ? " (broken stderr)" : "",
            ended ? "ended" : "still running (killed)",
            static_cast<long long>(elapsed),
            WIFSIGNALED(status) ? "signal" : "exit status",
            WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
        std::fputs(output.c_str(), stdout);
        std::fflush(stdout);

        HPX_TEST_MSG(ended, name(kind));
        if (kind == fault_kind::second_thread_fault)
        {
            HPX_TEST_MSG(
                WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SUCCESS,
                name(kind));
            return;
        }
        if (kind == fault_kind::reporter_fault)
        {
            HPX_TEST_MSG(
                WIFSIGNALED(status) && WTERMSIG(status) == SIGFPE, name(kind));
            return;
        }
        HPX_TEST_MSG(WIFSIGNALED(status), name(kind));
        if (ended && WIFSIGNALED(status))
        {
            HPX_TEST_EQ_MSG(WTERMSIG(status), SIGABRT, name(kind));
        }
        if (broken_stderr)
            return;

        HPX_TEST_MSG(
            output.find("{what}: Segmentation fault") != std::string::npos,
            name(kind));

        // a local-only runtime is locality 0
        HPX_TEST_MSG(
            output.find("{locality-id}: 0\n") != std::string::npos, name(kind));

        // The report goes to the output of the test, so that a failure of
        // the checks below shows what the handler reported (ctest shows the
        // output of failing tests).
        std::cout << "report of the child (" << name(kind) << "):\n"
                  << output << std::flush;

        check_origin(kind, output, child);
    }
}    // namespace

int main(int argc, char* argv[])
{
    run_child(fault_kind::hpx_thread, argc, argv);
    run_child(fault_kind::os_thread, argc, argv);
    run_child(fault_kind::hpx_thread, argc, argv, true);

    // the signal may arrive just outside the allocator's lock, try more than
    // once
    for (int i = 0; i != 5; ++i)
    {
        run_child(fault_kind::signal_in_malloc, argc, argv);
    }

    run_child(fault_kind::sent_with_kill, argc, argv);
    run_child(fault_kind::second_thread_fault, argc, argv);
    run_child(fault_kind::reporter_fault, argc, argv);

    return hpx::util::report_errors();
}
