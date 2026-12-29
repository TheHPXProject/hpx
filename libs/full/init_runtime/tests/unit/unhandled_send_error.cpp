//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A parcel sent without a write handler of its own gets the default one, which
// the parcel layer recognizes and skips: the installed parcel write handler has
// already seen the error. That recognition used to fail for parcels made
// outside of the parcelset module, as each module has its own vtables of
// hpx::function. The default handler then ran and rethrew an error that the
// installed handler hadn't taken, on a thread of the parcelport, which ended
// the program, although nothing waited for the parcel.
//
// This test sends such parcels from the test itself (another module than
// parcelset) to a locality whose process has been killed, but which is still
// known: sending to it fails, and the error isn't handled. The test passes if
// the program survives this, if the sends have actually failed, and if the
// errors have been reported (on std::cerr). The same is repeated with an
// installed parcel write handler that handles all errors: these must not be
// reported.
//
// A parcel that can't be sent because an argument fails to serialize is
// reported with the exception the serialization threw.
//
// The other locality is a worker process started with
// process::launch_connecting_locality() (see force_disconnect_worker.cpp), as
// this test runs as a single locality.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <system_error>
#include <type_traits>
#include <unordered_set>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// The same actions as in force_disconnect_worker.cpp, so the worker knows them
std::uint32_t ping_locality()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(ping_locality, ping_locality_action)

bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// An argument that fails to serialize
constexpr char const* serialization_error = "this argument can't be serialized";

struct failing_argument
{
    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
        if constexpr (std::is_same_v<Archive,
                          hpx::serialization::output_archive>)
        {
            throw std::runtime_error(serialization_error);
        }
    }
};

void take_failing_argument(failing_argument) {}
HPX_PLAIN_ACTION(take_failing_argument, take_failing_argument_action)

// How long a parcel to the killed locality may take to fail
constexpr std::chrono::seconds send_error_timeout(5);

// What the parcel layer writes to std::cerr for each error it reports instead
// of rethrowing it (the name of the function reporting it)
constexpr char const* report_marker = "invoke_if_not_default_handler";

// The part of such a report that names the destination of the parcel: the
// report shows the parcel as '{auxinfo}: ({<msb>, <lsb>}:...)' (see
// parcelset::dump_parcel), and the upper 32 bits of the msb of the gid of a
// locality, or of any object on it, identify that locality. Reports of sends
// to different workers can be told apart this way, so that reports of a
// worker of an earlier test, which may still come in, aren't counted for a
// later one.
std::string reports_of(hpx::id_type const& worker)
{
    // 8 hex digits and the terminating 0
    char prefix[9];
    std::snprintf(prefix, sizeof(prefix), "%08llx",
        static_cast<unsigned long long>(worker.get_gid().get_msb() >> 32));
    return std::string("{auxinfo}: ({") + prefix;
}

// The workers used so far, see reports_of: a worker must not get the
// locality id of an earlier one, or the reports of both would be mixed up
std::unordered_set<std::string> used_workers;

// Collects what is written to std::cerr while it is installed, and passes it
// on to the stream buffer it replaced, so that it still shows up in the output
// of the test. Errors are reported from threads of the parcelport, hence the
// lock.
class cerr_capture : public std::streambuf
{
public:
    cerr_capture()
      : old_(std::cerr.rdbuf(this))
    {
    }

    cerr_capture(cerr_capture const&) = delete;
    cerr_capture(cerr_capture&&) = delete;
    cerr_capture& operator=(cerr_capture const&) = delete;
    cerr_capture& operator=(cerr_capture&&) = delete;

    ~cerr_capture() override
    {
        std::cerr.rdbuf(old_);
    }

    // How often 'what' has been written so far
    std::size_t count(std::string const& what) const
    {
        std::lock_guard<std::mutex> l(mtx_);

        std::size_t result = 0;
        for (std::size_t pos = text_.find(what); pos != std::string::npos;
            pos = text_.find(what, pos + what.size()))
        {
            ++result;
        }
        return result;
    }

protected:
    int_type overflow(int_type const c) override
    {
        if (traits_type::eq_int_type(c, traits_type::eof()))
        {
            return traits_type::not_eof(c);
        }

        char const ch = traits_type::to_char_type(c);
        return xsputn(&ch, 1) == 1 ? c : traits_type::eof();
    }

    std::streamsize xsputn(char const* s, std::streamsize const n) override
    {
        std::lock_guard<std::mutex> l(mtx_);
        text_.append(s, static_cast<std::size_t>(n));
        return old_->sputn(s, n);
    }

    int sync() override
    {
        std::lock_guard<std::mutex> l(mtx_);
        return old_->pubsync();
    }

private:
    mutable std::mutex mtx_;
    std::string text_;
    std::streambuf* old_;
};

// The launch latch is released before the worker has finished starting its
// runtime, so wait until it runs
bool wait_for_worker_startup(hpx::id_type const& id)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do
    {
        hpx::future<bool> ready = hpx::async<worker_is_running_action>(id);
        if (ready.wait_until(deadline) != hpx::future_status::ready)
        {
            return false;
        }
        if (ready.get())
        {
            return true;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

// A worker process, started with process::launch_connecting_locality(), which
// is killed and removed (with hpx::force_disconnect) on the way out of the
// scope it lives in, whichever way the test leaves it
class worker_locality
{
public:
    explicit worker_locality(fs::path const& exe)
    {
        // Find the id of the worker as the one that wasn't there before
        std::unordered_set<hpx::id_type> before;
        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            before.insert(id);
        }

        child_ = process::launch_connecting_locality(
            fs::to_string(exe), {"--hpx:threads=1"}, {}, 0);
        child_.wait();

        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            if (!before.contains(id))
            {
                id_ = id;
                break;
            }
        }
    }

    worker_locality(worker_locality const&) = delete;
    worker_locality(worker_locality&&) = delete;
    worker_locality& operator=(worker_locality const&) = delete;
    worker_locality& operator=(worker_locality&&) = delete;

    ~worker_locality()
    {
        // Neither of them throws: the errors are of no interest anymore, a
        // test that gets here early has failed already
        kill();
        if (id_ && !removed_)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::force_disconnect(id_, ec);
        }
    }

    // Whether the worker has started and runs its runtime
    bool started() const
    {
        return child_ && id_ && wait_for_worker_startup(id_);
    }

    hpx::id_type const& id() const noexcept
    {
        return id_;
    }

    // Kill the worker. It stays known to AGAS until it is removed.
    void kill()
    {
        if (child_ && !killed_)
        {
            killed_ = true;

            // wait() doesn't rethrow an error, unlike get()
            child_.terminate().wait();
        }
    }

    // Remove the (killed) worker, so that ending this program doesn't try to
    // reach it
    void remove()
    {
        removed_ = true;

        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST_EQ(hpx::force_disconnect(id_, ec), 0);
        HPX_TEST(!ec);
    }

private:
    process::child child_;
    hpx::id_type id_;
    bool killed_ = false;
    bool removed_ = false;
};

// Start a worker, kill it, and send parcels without a handler of their own to
// it, made here, in the module of this test. The worker is removed once
// 'settled' (called with what the reports of this worker contain, see
// reports_of) returns true, or after send_error_timeout, but not before the
// parcels had some time to fail: removing it lets the sends still pending fail
// with an error that is always handled. Sends that have failed before may
// still report their errors after it was removed, so only the reports of
// this worker can be counted.
struct send_result
{
    // the number of probes that have told about a failed send
    std::size_t failed_sends = 0;

    // what the reports of the errors of sends to this worker contain
    std::string reports;
};

// Returns nothing if the worker didn't start.
template <typename Settled>
std::optional<send_result> send_to_killed_worker(
    fs::path const& exe, Settled&& settled)
{
    worker_locality worker(exe);
    HPX_TEST(worker.id());
    if (!worker.started())
    {
        HPX_TEST_MSG(false, "the worker didn't start");
        return std::nullopt;
    }

    std::string const reports = reports_of(worker.id());
    HPX_TEST_MSG(used_workers.insert(reports).second,
        "a worker got the locality id of an earlier one");

    // A call that succeeds, so that connections to the worker are cached
    constexpr ping_locality_action ping;
    HPX_TEST_EQ(
        ping(worker.id()), hpx::naming::get_locality_id_from_id(worker.id()));

    worker.kill();

    // Each connection still cached for the worker fails its first write and
    // is evicted, so up to HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY rounds can
    // be spent that way; the round after them has to connect anew, which fails
    // as well. Each round sends a parcel without a handler, and then a probe
    // with a handler of its own, which tells when the round is over and
    // whether sending failed.
    constexpr std::size_t rounds = HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY + 1;

    struct probe_state
    {
        std::atomic<bool> completed = false;
        std::atomic<bool> failed = false;
    };

    std::size_t failed_sends = 0;
    for (std::size_t i = 0; i != rounds; ++i)
    {
        // Made here, in the module of this test: before the fix, its default
        // write handler wasn't recognized, and the failed send ended the
        // program
        hpx::post<ping_locality_action>(worker.id());

        // A probe that times out leaves its handler pending, so the handler
        // keeps the state alive on its own
        auto probe = std::make_shared<probe_state>();
        hpx::post_cb<ping_locality_action>(
            worker.id(), [probe](std::error_code const& ec, auto const&) {
                probe->failed.store(
                    static_cast<bool>(ec), std::memory_order_relaxed);
                probe->completed.store(true, std::memory_order_release);
            });

        auto const deadline =
            std::chrono::steady_clock::now() + send_error_timeout;
        while (!probe->completed.load(std::memory_order_acquire) &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        if (probe->failed.load(std::memory_order_relaxed))
        {
            ++failed_sends;
        }
    }

    // Give the parcels without a handler time to fail as well. Before the fix,
    // the program would have ended by now.
    hpx::this_thread::sleep_for(std::chrono::milliseconds(500));

    auto const deadline = std::chrono::steady_clock::now() + send_error_timeout;
    while (!settled(reports) && std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST(hpx::is_running());

    worker.remove();
    return send_result{failed_sends, reports};
}

// Errors the installed parcel write handler doesn't handle are reported
void test_unhandled_send_error(fs::path const& exe, cerr_capture const& cerr)
{
    // Without fault tolerance, the installed parcel write handler leaves the
    // errors of sends to a locality that is still known unhandled
    hpx::get_config().tolerate_node_faults(false);

    std::optional<send_result> const result = send_to_killed_worker(exe,
        [&](std::string const& reports) { return cerr.count(reports) != 0; });
    if (!result)
    {
        return;
    }

    // The sends must actually have failed, or this test checks nothing
    HPX_TEST_LT(static_cast<std::size_t>(0), result->failed_sends);

    // ... and the errors of the parcels without a handler must have been
    // reported, as nothing has handled them, by the function that reports
    // them
    HPX_TEST_LT(static_cast<std::size_t>(0), cerr.count(result->reports));
    HPX_TEST_LT(static_cast<std::size_t>(0), cerr.count(report_marker));
}

// Errors the installed parcel write handler has handled aren't reported, also
// not the ones that tell that the destination has gone away, which are passed
// on to the write handlers of the parcels in any case
void test_handled_send_error(fs::path const& exe, cerr_capture const& cerr)
{
    // An installed parcel write handler that handles all errors, and counts
    // them
    auto const handled_errors = std::make_shared<std::atomic<std::size_t>>(0);
    hpx::parcel_write_handler_type const previous =
        hpx::set_parcel_write_handler(
            [handled_errors](
                std::error_code const& ec, hpx::parcelset::parcel const&) {
                if (ec)
                {
                    // a counter, it publishes nothing
                    handled_errors->fetch_add(1, std::memory_order_relaxed);
                }
                return true;
            });
    auto restore = hpx::experimental::scope_exit(
        [&previous]() { hpx::set_parcel_write_handler(previous); });

    std::optional<send_result> const result =
        send_to_killed_worker(exe, [&](std::string const&) {
            return handled_errors->load(std::memory_order_relaxed) != 0;
        });
    if (!result)
    {
        return;
    }

    // The sends must actually have failed, or this test checks nothing
    HPX_TEST_LT(static_cast<std::size_t>(0),
        handled_errors->load(std::memory_order_relaxed));

    // ... and none of their errors may have been reported. Only the reports
    // of this worker are counted: errors of sends to the worker of the test
    // before, which failed before it was removed, may still be reported.
    HPX_TEST_EQ(static_cast<std::size_t>(0), cerr.count(result->reports));
}

// The report of a parcel that nobody waits for tells why it couldn't be sent
void test_unhandled_serialization_error(
    fs::path const& exe, cerr_capture const& cerr)
{
    worker_locality worker(exe);
    HPX_TEST(worker.id());
    if (!worker.started())
    {
        HPX_TEST_MSG(false, "the worker didn't start");
        return;
    }

    // The worker doesn't know this action, but the parcel never gets there.
    hpx::post<take_failing_argument_action>(worker.id(), failing_argument{});

    auto const deadline = std::chrono::steady_clock::now() + send_error_timeout;
    while (cerr.count(serialization_error) == 0 &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST_LT(static_cast<std::size_t>(0), cerr.count(serialization_error));

    worker.kill();
    worker.remove();
}

// The tests, run as the HPX main function. 'cerr' is owned by main(), see
// there.
int run_tests(hpx::program_options::variables_map& vm, cerr_capture const& cerr)
{
    // the worker is next to the HPX libraries, unless given
    fs::path exe = hpx::util::find_prefix();
    exe /= "bin";
    exe /= "force_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    test_unhandled_serialization_error(exe, cerr);
    test_unhandled_send_error(exe, cerr);
    test_handled_send_error(exe, cerr);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("launch,l", value<std::string>(),
         "the process that will be launched and which connects back");
    // clang-format on

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    // The reports of unhandled errors name the parcel ({auxinfo}, see
    // reports_of) only with an exception verbosity of at least 1
    init_args.cfg = {
        "hpx.expect_connecting_localities!=1", "hpx.exception_verbosity!=1"};

    {
        // The capture lives as long as the runtime does: threads of the
        // parcelport can report errors of failed sends until the runtime has
        // stopped them, which hpx::finalize() doesn't wait for, while
        // hpx::init() returns only after it. Destroying the capture earlier
        // would let such a thread write into a destroyed object, as restoring
        // the stream buffer of std::cerr doesn't wait for a writer that has
        // already picked up this one. It is installed before the runtime
        // starts and removed after it has stopped, so no other thread uses
        // std::cerr while its stream buffer is exchanged.
        //
        // Not const: std::cerr writes into this object (see xsputn), and
        // modifying an object defined as const is undefined behavior, even
        // through the non-const pointer handed to std::cerr. The tests only
        // read from it, hence they take it by const reference.
        cerr_capture cerr;

        HPX_TEST_EQ_MSG(
            hpx::init(
                [&cerr](variables_map& vm) { return run_tests(vm, cerr); },
                argc, argv, init_args),
            0, "HPX main exited with non-zero status");
    }

    return hpx::util::report_errors();
}

#endif
