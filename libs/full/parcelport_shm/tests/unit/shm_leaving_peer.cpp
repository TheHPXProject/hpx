//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Large messages sent to a locality that is just leaving. A locality that
// leaves writes in its final barrier that it has finished into the segments
// of its peers, and doesn't wait for them (node_segments::barrier): a message
// to it that is halfway through the pages of the pair then has to end on the
// side of the sender, which goes on.
//
// This program is locality 0; it starts alone, and launches the worker
// shm_leaving_peer_worker as localities that connect to it:
//
//  1. the first worker connects, and the two call each other once over the
//     shared-memory parcelport;
//  2. the test asks it to leave, and meanwhile keeps sending it messages of
//     2 MB (many times the pages in flight for a pair) without answers, until
//     it has ended. Sends may fail or be dropped, but nothing may hang;
//  3. a second worker takes the slot of the first one, which is free again,
//     and gets messages of several sizes, which it checks and answers: what
//     was left of a message to the first worker doesn't disturb the new
//     pair;
//  4. the second worker leaves, and the test ends alone.
//
// The workers check the messages they get and report their checks with
// their exit code.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_PARCELPORT_SHM)
#include "shm_leaving_peer.hpp"

#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <unistd.h>

namespace fs = hpx::filesystem;
namespace process = hpx::components::process;

namespace {

    // the longest a step may take before the test takes it for hung
    constexpr auto step_timeout = std::chrono::seconds(120);

    // the messages sent to the worker that leaves: 2 MB each, at most
    // in_flight of them on their way at the same time
    constexpr std::size_t flood_size = std::size_t(2) * 1024 * 1024;
    constexpr std::size_t flood_seeds = 8;
    constexpr std::size_t in_flight = 8;

    // the test asks the worker to leave once this many have been sent
    constexpr std::size_t sent_before_leaving = 16;

    // the messages of several sizes that the second worker answers: less
    // than a page, a page and one more byte, more than all pages of the
    // pair, with and without a last page that is full
    constexpr std::size_t answer_sizes[] = {1, 65535, 65537, 8 * 65536 + 1,
        flood_size, flood_size + 7, std::size_t(3) * 1024 * 1024};
    constexpr std::size_t answer_rounds = 3;

    fs::path worker_exe;

    // a worker that runs: its process and its locality
    struct worker
    {
        process::child child;
        hpx::id_type locality;
    };

    // Launches a worker, which connects to this locality. The process
    // component passes --hpx:ignore-batch-env to it: it isn't a task of a
    // batch system, also where this test is one.
    worker launch()
    {
        worker w;
        w.child = process::launch_connecting_locality(
            hpx::launch::async, fs::to_string(worker_exe), {"--hpx:threads=2"});
        hpx::future<hpx::id_type> locality = w.child.locality();
        if (locality.wait_for(step_timeout) != hpx::future_status::ready)
        {
            HPX_TEST_MSG(false, "the worker didn't connect in time");
            w.child.terminate(hpx::launch::sync);
            return w;
        }
        try
        {
            w.locality = locality.get();
        }
        catch (std::exception const& e)
        {
            // it has ended before it connected
            HPX_TEST_MSG(false, e.what());
        }
        return w;
    }

    // The slots of the localities of this application whose segments exist:
    // /hpx-shm-<uid>-<key>-<slot>-<generation>, with the key as
    // slot_directory makes it. The name of the segment for each.
    std::map<std::size_t, std::string> segments()
    {
        std::string key = hpx::util::format("{}-{}",
            hpx::get_config_entry("hpx.agas.address", ""),
            hpx::get_config_entry("hpx.agas.port", ""));
        std::ranges::replace_if(
            key,
            [](unsigned char const c) {
                return !std::isalnum(c) && c != '.' && c != '-' && c != '_';
            },
            '_');
        std::string const prefix =
            hpx::util::format("hpx-shm-{}-{}-", ::getuid(), key);

        std::map<std::size_t, std::string> found;
        std::error_code ec;
        std::ranges::for_each(fs::directory_iterator("/dev/shm", ec),
            [&](fs::directory_entry const& entry) {
                std::string const name = entry.path().filename().string();
                if (!name.starts_with(prefix))
                {
                    return;
                }
                std::string_view const rest =
                    std::string_view(name).substr(prefix.size());
                std::size_t slot = 0;
                auto const [end, error] = std::from_chars(
                    rest.data(), rest.data() + rest.size(), slot);
                // the generation: a dash and 16 hexadecimal digits
                if (error == std::errc() &&
                    std::string_view(end, rest.data() + rest.size()).size() ==
                        17 &&
                    *end == '-')
                {
                    found[slot] = name;
                }
            });
        return found;
    }

    bool is_registered(hpx::id_type const& locality)
    {
        std::vector<hpx::id_type> const all = hpx::find_all_localities();
        return std::ranges::find(all, locality) != all.end();
    }

    // Both call each other once, each over the shared-memory parcelport of
    // the same application.
    void greet(worker const& w)
    {
        std::string const mine = leaving_peer_shm();
        HPX_TEST_EQ(hpx::get_config_entry("hpx.parcel.shm.enable", "1"),
            std::string("1"));
        hpx::future<std::string> theirs =
            hpx::async<leaving_peer_shm_action>(w.locality);
        if (theirs.wait_for(step_timeout) != hpx::future_status::ready)
        {
            HPX_TEST_MSG(false, "the worker didn't answer in time");
            return;
        }
        HPX_TEST_EQ(theirs.get(), mine);
    }

    // Waits until the worker has ended, with exit code 0, and is gone here.
    void wait_until_left(worker& w, hpx::future<int>& exited)
    {
        if (exited.wait_for(step_timeout) != hpx::future_status::ready)
        {
            HPX_TEST_MSG(false, "the worker didn't end in time");
            w.child.terminate(hpx::launch::sync);
            return;
        }
        HPX_TEST_EQ(exited.get(), 0);

        auto const deadline = std::chrono::steady_clock::now() + step_timeout;
        while (is_registered(w.locality) &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        HPX_TEST(!is_registered(w.locality));
    }

    // What became of the messages sent to the worker that leaves: those
    // that were sent, those whose sends failed (their write handler got an
    // error), and those that couldn't even be started (post_cb threw).
    // Shared with the write handlers, which may run after the step is over.
    struct flood_counts
    {
        std::atomic<std::size_t> sent{0};
        std::atomic<std::size_t> failed{0};
        std::atomic<std::size_t> threw{0};

        [[nodiscard]] std::size_t done() const noexcept
        {
            return sent.load(std::memory_order_relaxed) +
                failed.load(std::memory_order_relaxed) +
                threw.load(std::memory_order_relaxed);
        }
    };

    // Asks the worker to leave, and keeps sending it messages of 2 MB,
    // in_flight at a time, until it has ended.
    void leave_while_sending(worker& w)
    {
        std::vector<std::vector<unsigned char>> flood(flood_seeds);
        std::ranges::transform(std::views::iota(std::size_t(0), flood_seeds),
            flood.begin(), [](std::size_t const seed) {
                return leaving_peer_pattern(seed, flood_size);
            });

        auto const counts = std::make_shared<flood_counts>();
        auto const handler = [counts](std::error_code const& ec,
                                 hpx::parcelset::parcel const&) {
            (ec ? counts->failed : counts->sent)
                .fetch_add(1, std::memory_order_relaxed);
        };

        hpx::future<int> exited = w.child.wait_for_exit();
        auto const deadline = std::chrono::steady_clock::now() + step_timeout;
        std::size_t posted = 0;
        bool leave_requested = false;
        while (
            !exited.is_ready() && std::chrono::steady_clock::now() < deadline)
        {
            if (!leave_requested &&
                counts->sent.load(std::memory_order_relaxed) >=
                    sent_before_leaving)
            {
                hpx::post<leaving_peer_leave_action>(w.locality);
                leave_requested = true;
            }
            if (counts->done() + in_flight <= posted)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            std::size_t const seed = posted % flood_seeds;
            ++posted;
            try
            {
                hpx::post_cb<leaving_peer_sink_action>(
                    w.locality, handler, seed, flood[seed]);
            }
            catch (std::exception const&)
            {
                // the worker is gone here already
                counts->threw.fetch_add(1, std::memory_order_relaxed);
            }
        }
        HPX_TEST(leave_requested);
        wait_until_left(w, exited);

        // every message has ended one way or the other
        auto const until = std::chrono::steady_clock::now() + step_timeout;
        while (
            counts->done() < posted && std::chrono::steady_clock::now() < until)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        HPX_TEST_LTE(posted, counts->done());
        HPX_TEST_LTE(sent_before_leaving, counts->sent.load());
        hpx::util::format_to(std::cout,
            "2. the first worker has left: of {} messages sent to it, {} were "
            "sent, {} failed, {} weren't started\n",
            posted, counts->sent.load(), counts->failed.load(),
            counts->threw.load())
            << std::flush;
    }

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
    // the parcels this locality has sent over shm: with them counted, the
    // test sees that its parcels didn't go over TCP
    std::int64_t shm_parcels_sent()
    {
        return hpx::parcelset::get_parcel_handler().get_parcel_send_count(
            "shm", false);
    }

    // A send is counted once it has been published: its answer may arrive
    // first. Waits up to 10 s for the count.
    bool shm_parcels_sent_reach(std::int64_t const count)
    {
        auto const until =
            std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (shm_parcels_sent() < count)
        {
            if (std::chrono::steady_clock::now() > until)
            {
                return false;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }
#endif

    // Sends messages of several sizes to the worker, all at the same time,
    // which it checks and answers; checks the answers.
    void send_and_check_answers(worker const& w)
    {
        // the seed and the size of each message
        std::size_t const count = answer_rounds * std::size(answer_sizes);
        std::vector<std::pair<std::size_t, std::size_t>> messages(count);
        std::ranges::transform(std::views::iota(std::size_t(0), count),
            messages.begin(), [](std::size_t const i) {
                return std::pair(
                    100 + i, answer_sizes[i % std::size(answer_sizes)]);
            });

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        std::int64_t const sent_before = shm_parcels_sent();
#endif
        std::vector<hpx::future<std::vector<unsigned char>>> answers;
        std::ranges::transform(messages, std::back_inserter(answers),
            [&](std::pair<std::size_t, std::size_t> const& m) {
                return hpx::async<leaving_peer_echo_action>(w.locality, m.first,
                    leaving_peer_pattern(m.first, m.second));
            });

        auto all = hpx::when_all(answers);
        if (all.wait_for(step_timeout) != hpx::future_status::ready)
        {
            HPX_TEST_MSG(false, "the answers didn't arrive in time");
            return;
        }
        answers = all.get();
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        // the messages to the worker in the slot used before went over shm
        HPX_TEST(shm_parcels_sent_reach(
            sent_before + static_cast<std::int64_t>(messages.size())));
#endif

        // the difference type of iota over std::size_t may be wider
        auto const right = static_cast<std::size_t>(std::ranges::count_if(
            std::views::iota(std::size_t(0), messages.size()),
            [&](std::size_t const i) {
                auto const& [seed, size] = messages[i];
                return answers[i].get() ==
                    leaving_peer_pattern(leaving_peer_answer_seed(seed), size);
            }));
        HPX_TEST_EQ(right, messages.size());
        hpx::util::format_to(std::cout,
            "3. the second worker has answered {} of {} messages right\n",
            right, messages.size())
            << std::flush;
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    worker_exe = fs::path(hpx::util::find_prefix()) / "bin" /
        "shm_leaving_peer_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        worker_exe = vm["launch"].as<std::string>();
    }

    // this locality is the only one of the application
    HPX_TEST_EQ(hpx::find_all_localities().size(), std::size_t(1));
    std::map<std::size_t, std::string> const alone = segments();
    HPX_TEST_EQ(alone.size(), std::size_t(1));

    // 1. the first worker connects, in the next slot
    worker first = launch();
    if (!first.locality)
    {
        return hpx::finalize();
    }
    greet(first);
    std::map<std::size_t, std::string> const with_first = segments();
    HPX_TEST_EQ(with_first.size(), std::size_t(2));
    hpx::util::format_to(std::cout, "1. the first worker runs as locality {}\n",
        hpx::naming::get_locality_id_from_id(first.locality))
        << std::flush;

    // 2. it leaves while messages to it are on their way
    leave_while_sending(first);

    // 3. the second worker takes the same slot, with a new segment
    worker second = launch();
    if (!second.locality)
    {
        return hpx::finalize();
    }
    greet(second);
    std::map<std::size_t, std::string> const with_second = segments();
    HPX_TEST_EQ(with_second.size(), std::size_t(2));
    HPX_TEST(std::ranges::equal(
        std::views::keys(with_first), std::views::keys(with_second)));
    HPX_TEST(with_first != with_second);
    send_and_check_answers(second);

    // 4. the second worker leaves, this one ends alone
    hpx::future<int> exited = second.child.wait_for_exit();
    hpx::post<leaving_peer_leave_action>(second.locality);
    wait_until_left(second, exited);
    HPX_TEST_EQ(hpx::find_all_localities().size(), std::size_t(1));
    HPX_TEST(segments() == alone);
    hpx::util::format_to(std::cout, "4. the second worker has left\n")
        << std::flush;

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc;
    // clang-format off
    desc.add_options()
        ("launch", hpx::program_options::value<std::string>(),
         "the worker that the test launches");
    // clang-format on

    hpx::init_params params;
    params.desc_cmdline = desc;

    // the workers connect to this locality while it runs
    params.cfg.emplace_back("hpx.expect_connecting_localities!=1");

    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
