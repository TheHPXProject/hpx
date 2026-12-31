//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality other than locality 0 that has joined locality 0 under
// supervision watches it with its failure detection. Once it finds locality 0
// failed, it calls the handler set with
// hpx::supervision::set_root_locality_failed_handler(), or ends the process
// with hpx::supervision::root_locality_failed_exit_code. A locality that
// leaves normally, or an application that ends normally, must not trigger
// that.
//
// This test is locality 0. It launches a worker (see
// root_locality_failed_worker.cpp) as a connecting locality, which joins
// locality 0 under supervision, and checks how the worker ends, for the
// scenario given with --scenario:
//
//   handler, handler_before_init, handler_returns, default, default_flushes
//       Locality 0 vanishes from the worker's view: it stops its supervision
//       heartbeat (and failure detection), which the worker can't tell from
//       locality 0 having died, as it sees the same: no heartbeats anymore.
//       This process keeps running, though, so that it can check the
//       worker's exit code. The worker's handler (or the default one) has to
//       end it with the expected exit code. With default_flushes, the
//       default handler also has to flush what the worker buffered in
//       std::cout, although writing to std::cerr throws.
//   leave
//       The worker leaves supervision (hpx::supervision::finalize()), then
//       locality 0 vanishes as above, then the worker leaves the application
//       (hpx::disconnect()): exit code 0.
//   finalize_supervision
//       Locality 0 leaves supervision first, while the worker stays: the
//       worker must still be running a while after locality 0 left. Then
//       the worker leaves supervision, and locality 0 ends the application
//       (hpx::finalize()): the worker must end with 0.
//   finalize_application
//       The worker leaves supervision first, then locality 0, which then
//       ends the application: the worker must end with 0.
//
//       Every locality has to leave supervision before the application ends
//       (the termination detection hpx::finalize() runs first never sees the
//       background loops of supervision run out of work).
//   crash (Linux only)
//       Locality 0 really ends (std::_Exit()). Its process is a child of
//       this process, which becomes the parent of the worker once locality 0
//       has ended (PR_SET_CHILD_SUBREAPER), so that it can collect the
//       worker's exit code, which must be
//       hpx::supervision::root_locality_failed_exit_code.
//
// In the scenarios in which locality 0 ends before the worker, the worker
// writes its result to a file once hpx::init() returned there.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "root_locality_failed_actions.hpp"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <cerrno>

#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace process = hpx::components::process;

namespace {

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{120};

    // the file the worker writes its result to, see main()
    std::string result_file;

#if defined(__linux__)
    // the scenario crash: where locality 0 writes the process id of the
    // worker to, see run_crash_scenario()
    int worker_pid_pipe = -1;
#endif

    template <typename F>
    bool wait_until(F&& f)
    {
        auto const deadline = std::chrono::steady_clock::now() + test_deadline;
        while (!f())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return true;
    }

    // The scenario the worker runs, for the scenario of this test.
    std::string worker_scenario(std::string const& scenario)
    {
        if (scenario == "finalize_supervision" ||
            scenario == "finalize_application")
        {
            return "stay";
        }
        if (scenario == "crash")
        {
            return "default";
        }
        return scenario;
    }

    // The exit code the worker has to end with once locality 0 vanished.
    int expected_exit_code(std::string const& scenario)
    {
        if (scenario == "handler" || scenario == "handler_before_init")
        {
            return handler_exit_code;
        }
        if (scenario == "handler_returns")
        {
            return handler_returned_exit_code;
        }
        if (scenario == "default" || scenario == "default_flushes")
        {
            return hpx::supervision::root_locality_failed_exit_code;
        }
        return 0;
    }

    // Waits for the worker to end, and checks its exit code.
    void expect_exit_code(process::child& worker, int const expected)
    {
        hpx::future<int> f = worker.wait_for_exit();
        bool const ended =
            f.wait_for(test_deadline) == hpx::future_status::ready;
        HPX_TEST(ended);
        if (ended)
        {
            HPX_TEST_EQ(f.get(), expected);
        }
        else
        {
            worker.terminate(hpx::launch::sync);
        }
    }

    // Locality 0 vanishes from the worker's view: it stops its heartbeat
    // (and its own failure detection), as if it had died.
    void vanish()
    {
        hpx::supervision::testing::stop_background_loops();
    }

    // The scenario default_flushes: the default handler has to have flushed
    // what the worker buffered in std::cout to the file it redirected it to.
    void check_flushed_output()
    {
        std::string const file = flush_check_file(result_file);

        std::string output;
        {
            std::ifstream in(file);
            std::getline(in, output);
        }
        HPX_TEST_EQ(output, std::string(flush_check_text));

        std::error_code ec;
        std::filesystem::remove(file, ec);
    }

    void run_vanish_scenario(std::string const& scenario,
        process::child& worker, hpx::id_type const& target)
    {
        vanish();
        expect_exit_code(worker, expected_exit_code(scenario));

        if (scenario == "default_flushes")
        {
            check_flushed_output();
        }

        // shutting down would wait for the worker otherwise
        HPX_TEST_EQ(hpx::force_disconnect(target), 0);
    }

    // Asks the worker to leave supervision, and waits until it has. The
    // worker stays connected to the application.
    void make_worker_leave_supervision(hpx::id_type const& target)
    {
        hpx::post<request_leave_action>(target);
        HPX_TEST(wait_until([&] {
            return hpx::async<worker_left_supervision_action>(target).get();
        }));
    }

    void run_leave_scenario(process::child& worker, hpx::id_type const& target)
    {
        make_worker_leave_supervision(target);

        // The worker doesn't watch locality 0 anymore, so this must not end
        // it. It leaves the application by itself after detection_window.
        vanish();
        expect_exit_code(worker, 0);
    }

    // Every locality has to leave supervision before the application ends:
    // hpx::finalize() on locality 0 first waits for all localities to run out
    // of work, which supervision's background loops never do. The two
    // scenarios below differ in which locality leaves first.
    void run_finalize_supervision_scenario(hpx::id_type const& target)
    {
        // Locality 0 leaves supervision first: its heartbeat stops, which the
        // worker must not take for a failure, as locality 0 told it that it
        // completed.
        hpx::supervision::finalize();

        // The worker stops watching locality 0 once it got that: wait for
        // this, so that the check below doesn't pass just because failure
        // detection on the worker hasn't come to locality 0 yet.
        HPX_TEST(wait_until([&] {
            return !hpx::async<worker_probes_root_action>(target).get();
        }));

        // A probe of locality 0 may have been under way already: give it the
        // time it would need to find a failure.
        hpx::this_thread::sleep_for(detection_window);
        HPX_TEST(hpx::async<worker_is_running_action>(target).get());

        make_worker_leave_supervision(target);
    }

    void run_finalize_application_scenario(hpx::id_type const& target)
    {
        // The worker leaves supervision first, then locality 0. Ending the
        // application afterwards must not look like a failure of locality 0
        // to the worker either.
        make_worker_leave_supervision(target);
        hpx::supervision::finalize();
    }

#if defined(__linux__)
    // The scenario crash, on locality 0: tells the test process the process
    // id of the worker, and ends.
    [[noreturn]] void crash(hpx::id_type const& target)
    {
        int const pid = hpx::async<worker_pid_action>(target).get();
        bool const written =
            ::write(worker_pid_pipe, &pid, sizeof(pid)) == sizeof(pid);
        HPX_TEST(written);

        std::_Exit(hpx::util::report_errors());
    }
#endif
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    std::string const scenario = vm["scenario"].as<std::string>();

    // The worker may end without leaving; sending to it then must not end
    // this process.
    hpx::get_config().tolerate_node_faults(true);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::init(hpx::launch::sync);

    process::child worker =
        process::launch_connecting_locality(vm["launch"].as<std::string>(),
            {"--hpx:threads=2", "--scenario=" + worker_scenario(scenario),
                "--result-file=" + result_file},
            {}, 1);
    worker.wait();
    HPX_TEST(worker);

    auto const remote_localities = hpx::find_remote_localities();
    HPX_TEST_EQ(remote_localities.size(), static_cast<std::size_t>(1));
    if (remote_localities.size() != 1)
    {
        hpx::supervision::finalize();
        return hpx::finalize();
    }

    hpx::id_type const& target = remote_localities.front();

    // The worker joined locality 0 during its init(), probes it, and has set
    // up its scenario.
    HPX_TEST(wait_until(
        [&] { return hpx::async<worker_watches_root_action>(target).get(); }));

    if (scenario == "stale_epoch")
    {
        hpx::post<request_leave_action>(target);
        expect_exit_code(worker, handler_returned_exit_code);
        HPX_TEST_EQ(hpx::force_disconnect(target), 0);
    }
    else if (scenario == "leave")
    {
        run_leave_scenario(worker, target);
    }
    else if (scenario == "finalize_supervision")
    {
        run_finalize_supervision_scenario(target);
        return hpx::finalize();
    }
    else if (scenario == "finalize_application")
    {
        run_finalize_application_scenario(target);
        return hpx::finalize();
    }
#if defined(__linux__)
    else if (scenario == "crash")
    {
        crash(target);
    }
#endif
    else
    {
        run_vanish_scenario(scenario, worker, target);
    }

    hpx::supervision::finalize();
    return hpx::finalize();
}

namespace {

    // Checks the result the worker wrote once its hpx::init() returned, for
    // the scenarios in which the worker ends after locality 0.
    void check_worker_result()
    {
        auto const deadline = std::chrono::steady_clock::now() + test_deadline;
        std::string result;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (std::ifstream in(result_file); in >> result)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        HPX_TEST_EQ(result, std::string("0"));

        std::error_code ec;
        std::filesystem::remove(result_file, ec);
    }

#if defined(__linux__)
    // Waits until the child process pid has ended, but not beyond deadline.
    // Returns whether it has ended, and its status in status.
    bool wait_for_child(pid_t const pid, int& status,
        std::chrono::steady_clock::time_point const deadline)
    {
        for (;;)
        {
            pid_t const ended = ::waitpid(pid, &status, WNOHANG);
            if (ended == pid)
            {
                return true;
            }
            if ((ended < 0 && errno != EINTR) ||
                std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    // Ends the child process pid, which didn't end in time, and collects it.
    void kill_child(pid_t const pid)
    {
        ::kill(pid, SIGKILL);

        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR)
        {
            // interrupted by a signal, wait again
        }
    }

    // Ends and collects every child process this process still has. Used
    // where the worker's process id didn't arrive: the worker would be left
    // running otherwise, reparented to this process once locality 0 has
    // ended (see PR_SET_CHILD_SUBREAPER below), as this process doesn't know
    // its process id. Locality 0 has ended and was collected when this is
    // called, so the worker is a child of this process by then.
    void kill_remaining_children()
    {
        // Lists the children of the given thread, the main thread of this
        // process here, which orphans are reparented to.
        std::string const children_file =
            "/proc/self/task/" + std::to_string(::getpid()) + "/children";

        std::vector<pid_t> children;
        {
            std::ifstream in(children_file);
            pid_t pid = 0;
            while (in >> pid)
            {
                children.push_back(pid);
            }
        }

        for (pid_t const pid : children)
        {
            kill_child(pid);
        }
    }

    // The scenario crash: runs locality 0 in a child process, and collects
    // the exit code of the worker once locality 0 has ended.
    int run_crash_scenario(
        int argc, char* argv[], hpx::init_params const& init_args)
    {
        // Orphaned descendants (the worker, once locality 0 has ended) are
        // reparented to this process, so that it can wait for them.
        HPX_TEST_EQ(::prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0), 0);

        int fds[2];
        if (::pipe(fds) != 0)
        {
            HPX_TEST(false);
            return hpx::util::report_errors();
        }

        // No HPX runtime has been started in this process: the child starts
        // the one of locality 0.
        pid_t const root = ::fork();
        if (root == 0)
        {
            ::close(fds[0]);
            worker_pid_pipe = fds[1];

            // hpx_main() ends the process (see crash())
            hpx::init(argc, argv, init_args);
            std::_Exit(EXIT_FAILURE);
        }
        ::close(fds[1]);
        HPX_TEST(root > 0);
        if (root <= 0)
        {
            return hpx::util::report_errors();
        }

        // the process id of the worker, once it watches locality 0
        int worker = -1;
        pollfd pfd{fds[0], POLLIN, 0};
        if (::poll(&pfd, 1,
                static_cast<int>(
                    std::chrono::milliseconds(test_deadline).count())) == 1)
        {
            if (::read(fds[0], &worker, sizeof(worker)) != sizeof(worker))
            {
                worker = -1;
            }
        }
        ::close(fds[0]);

        // Locality 0 ends right after it wrote the process id. If it didn't
        // write it in time, it still runs, waiting for the worker, and won't
        // end by itself: end it right away.
        int status = 0;
        bool const root_ended = wait_for_child(root, status,
            std::chrono::steady_clock::now() +
                (worker > 0 ? test_deadline : std::chrono::seconds(0)));
        HPX_TEST(root_ended);
        if (!root_ended)
        {
            kill_child(root);
        }
        else
        {
            HPX_TEST(WIFEXITED(status) && WEXITSTATUS(status) == 0);
        }

        HPX_TEST(worker > 0);
        if (worker <= 0)
        {
            // The worker may have started but never answered locality 0.
            kill_remaining_children();
            return hpx::util::report_errors();
        }

        // the worker has to notice and end by itself
        bool const worker_ended = wait_for_child(
            worker, status, std::chrono::steady_clock::now() + test_deadline);
        HPX_TEST(worker_ended);
        if (!worker_ended)
        {
            kill_child(worker);
            return hpx::util::report_errors();
        }

        HPX_TEST(WIFEXITED(status));
        if (WIFEXITED(status))
        {
            HPX_TEST_EQ(WEXITSTATUS(status),
                hpx::supervision::root_locality_failed_exit_code);
        }
        else if (WIFSIGNALED(status))
        {
            std::fprintf(
                stderr, "the worker ended with signal %d\n", WTERMSIG(status));
        }
        return hpx::util::report_errors();
    }
#endif
}    // namespace

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("launch,l", value<std::string>()->required(),
        "the process that will be launched and which connects back")(
        "scenario", value<std::string>()->required(), "what to check");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};

    std::string const scenario = find_option(argc, argv, "--scenario");

    // unique, as the scenarios may run at the same time
    result_file = (std::filesystem::temp_directory_path() /
        ("root_locality_failed." + scenario + "." +
            std::to_string(std::random_device{}()) + ".result"))
                      .string();

#if defined(__linux__)
    if (scenario == "crash")
    {
        return run_crash_scenario(argc, argv, init_args);
    }
#else
    if (scenario == "crash")
    {
        // needs a way to collect the exit code of a grandchild process
        return 0;
    }
#endif

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);

    if (scenario == "finalize_supervision" ||
        scenario == "finalize_application")
    {
        check_worker_result();
    }
    else
    {
        std::error_code ec;
        std::filesystem::remove(result_file, ec);
    }

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
