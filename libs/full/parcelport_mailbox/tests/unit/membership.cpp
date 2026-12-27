//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The membership of the mailbox parcelports: which peers messages are
// exchanged with, for transports whose peers come and go and for those whose
// peers are all there from start to end.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace mailbox = hpx::parcelset::policies::mailbox;
using mailbox::member_state;

// transports that say whether their peers come and go, or don't say it
struct static_transport
{
};
struct dynamic_transport
{
    static constexpr bool dynamic_membership = true;
};
struct explicitly_static_transport
{
    static constexpr bool dynamic_membership = false;
};

// The run of peer pe with the given generation joins and becomes a member.
void make_member(
    mailbox::membership<true>& m, std::size_t pe, std::uint64_t generation)
{
    HPX_TEST(m.join(pe, generation));
    HPX_TEST(m.change(pe, member_state::joining, member_state::member));
}

static_assert(!mailbox::detail::dynamic_membership<static_transport>());
static_assert(mailbox::detail::dynamic_membership<dynamic_transport>());
static_assert(
    !mailbox::detail::dynamic_membership<explicitly_static_transport>());

// Every peer is a member from start to end, and nothing is stored: the
// static case costs the transports that have it nothing.
static_assert(std::is_empty_v<mailbox::membership<false>>);
static_assert(mailbox::membership<false>::is_member(7));
static_assert(mailbox::membership<false>::state(3) == member_state::member);
static_assert(mailbox::membership<false>::reachable(5));

// the way through the states, and the shortcuts for a peer that dies
static_assert(
    mailbox::allowed_change(member_state::absent, member_state::joining));
static_assert(
    mailbox::allowed_change(member_state::joining, member_state::member));
static_assert(
    mailbox::allowed_change(member_state::joining, member_state::gone));
static_assert(
    mailbox::allowed_change(member_state::member, member_state::leaving));
static_assert(
    mailbox::allowed_change(member_state::member, member_state::gone));
static_assert(
    mailbox::allowed_change(member_state::leaving, member_state::gone));
static_assert(
    mailbox::allowed_change(member_state::gone, member_state::absent));

// nothing skips the handshake, and a peer that left doesn't come back
// without becoming absent first
static_assert(
    !mailbox::allowed_change(member_state::absent, member_state::member));
static_assert(
    !mailbox::allowed_change(member_state::leaving, member_state::member));
static_assert(
    !mailbox::allowed_change(member_state::gone, member_state::joining));
static_assert(
    !mailbox::allowed_change(member_state::member, member_state::absent));

void test_start()
{
    constexpr std::size_t num_pes = 5;
    mailbox::membership<true> const m(num_pes, 4);

    // this PE is a member of its own application, the others are absent
    for (std::size_t pe = 0; pe != num_pes; ++pe)
    {
        HPX_TEST(m.state(pe) ==
            (pe == 4 ? member_state::member : member_state::absent));
        HPX_TEST_EQ(m.is_member(pe), pe == 4);
    }

    // a rank beyond the layout is no member either
    HPX_TEST(!m.is_member(num_pes));
}

void test_not_enabled()
{
    // of a parcelport that isn't enabled
    mailbox::membership<true> const m;
    HPX_TEST(!m.is_member(0));
}

void test_join_and_leave()
{
    mailbox::membership<true> m(3, 0);

    HPX_TEST(m.change(1, member_state::absent, member_state::joining));
    HPX_TEST(!m.is_member(1));
    HPX_TEST(m.change(1, member_state::joining, member_state::member));
    HPX_TEST(m.is_member(1));

    // a peer that leaves is no member anymore, its pages are still read
    HPX_TEST(m.change(1, member_state::member, member_state::leaving));
    HPX_TEST(!m.is_member(1));
    HPX_TEST(m.change(1, member_state::leaving, member_state::gone));

    // its slot can be taken by a new run of it
    HPX_TEST(m.change(1, member_state::gone, member_state::absent));
    HPX_TEST(m.change(1, member_state::absent, member_state::joining));
    HPX_TEST(m.change(1, member_state::joining, member_state::member));
    HPX_TEST(m.is_member(1));

    // the other peer wasn't touched
    HPX_TEST(m.state(2) == member_state::absent);
}

void test_first_news_wins()
{
    mailbox::membership<true> m(2, 0);
    make_member(m, 1, 11);

    // Two sources tell that the peer died (e.g. the driver and HPX): the
    // first one changes the state, the second one finds it changed.
    HPX_TEST(m.change(1, member_state::member, member_state::gone));
    HPX_TEST(!m.change(1, member_state::member, member_state::gone));
    HPX_TEST(m.state(1) == member_state::gone);

    // and an orderly leave that comes too late finds it gone as well
    HPX_TEST(!m.change(1, member_state::member, member_state::leaving));
    HPX_TEST(m.state(1) == member_state::gone);
}

void test_reachable_and_version()
{
    mailbox::membership<true> m(2, 0);
    std::uint64_t version = m.version();

    // pages and credits are exchanged with members and with peers that
    // leave, until they are gone
    HPX_TEST(!m.reachable(1));
    HPX_TEST(m.change(1, member_state::absent, member_state::joining));
    HPX_TEST(!m.reachable(1));
    HPX_TEST(m.change(1, member_state::joining, member_state::member));
    HPX_TEST(m.reachable(1));
    HPX_TEST(m.change(1, member_state::member, member_state::leaving));
    HPX_TEST(m.reachable(1));
    HPX_TEST(m.change(1, member_state::leaving, member_state::gone));
    HPX_TEST(!m.reachable(1));

    // every change counts, a change that doesn't happen doesn't
    HPX_TEST_EQ(m.version(), version + 4);
    version = m.version();
    HPX_TEST(!m.change(1, member_state::member, member_state::gone));
    HPX_TEST_EQ(m.version(), version);
}

void test_make_leaving()
{
    mailbox::membership<true> m(4, 0);

    // a member leaves: no member anymore, but still reached
    make_member(m, 1, 11);
    std::uint64_t const version = m.version();
    HPX_TEST(m.make_leaving(1));
    HPX_TEST(m.state(1) == member_state::leaving);
    HPX_TEST(!m.is_member(1));
    HPX_TEST(m.reachable(1));
    HPX_TEST_EQ(m.version(), version + 1);
    HPX_TEST(!m.make_leaving(1));
    HPX_TEST_EQ(m.version(), version + 1);

    // a joining peer has exchanged nothing yet: it is gone at once
    HPX_TEST(m.change(2, member_state::absent, member_state::joining));
    HPX_TEST(m.make_leaving(2));
    HPX_TEST(m.state(2) == member_state::gone);

    // nothing to leave for one that is gone or absent; out of range ignored
    HPX_TEST(!m.make_leaving(2));
    HPX_TEST(!m.make_leaving(3));
    HPX_TEST(m.state(3) == member_state::absent);
    HPX_TEST(!m.make_leaving(4));

    // a peer that leaves and dies is made gone by whoever learns it
    HPX_TEST(m.make_gone(1));
    HPX_TEST(m.state(1) == member_state::gone);
}

void test_make_gone()
{
    mailbox::membership<true> m(4, 0);
    std::uint64_t const version = m.version();

    // from joining, member and leaving, whoever tells first
    HPX_TEST(m.change(1, member_state::absent, member_state::joining));
    HPX_TEST(m.make_gone(1));
    HPX_TEST(m.state(1) == member_state::gone);
    HPX_TEST(!m.make_gone(1));

    make_member(m, 2, 11);
    HPX_TEST(m.make_gone(2));
    HPX_TEST(m.state(2) == member_state::gone);

    make_member(m, 3, 11);
    HPX_TEST(m.change(3, member_state::member, member_state::leaving));
    HPX_TEST(m.make_gone(3));
    HPX_TEST(m.state(3) == member_state::gone);

    // the 1 + 2 + 3 changes and the three times make_gone made a peer gone
    HPX_TEST_EQ(m.version(), version + 1 + 2 + 3 + 3);

    // a peer that is absent has no run to end, and one reset after it was
    // gone (absent again) neither; a pe out of range is ignored
    HPX_TEST(m.change(1, member_state::gone, member_state::absent));
    HPX_TEST(!m.make_gone(1));
    HPX_TEST(m.state(1) == member_state::absent);
    HPX_TEST(!m.make_gone(4));
}

// Every run of a peer has a generation, which the localities of the run
// carry: a run that joined last keeps it while it leaves and is gone, the
// next run brings its own.
void test_generations()
{
    mailbox::membership<true> m(3, 0);
    HPX_TEST_EQ(m.generation(0), std::uint64_t(0));
    m.set_my_generation(7);
    HPX_TEST_EQ(m.generation(0), std::uint64_t(7));

    // a peer that never joined has none; generation 0 names whichever run
    // is there (the AGAS locality), any other none yet
    HPX_TEST_EQ(m.generation(1), std::uint64_t(0));
    HPX_TEST(m.state_of_run(1, 0) == member_state::absent);
    HPX_TEST(m.state_of_run(1, 11) == member_state::absent);

    // the first run of peer 1 joins with its generation
    HPX_TEST(m.join(1, 11));
    HPX_TEST(m.state(1) == member_state::joining);
    HPX_TEST_EQ(m.generation(1), std::uint64_t(11));
    HPX_TEST(m.state_of_run(1, 0) == member_state::joining);
    HPX_TEST(m.state_of_run(1, 11) == member_state::joining);
    HPX_TEST(m.state_of_run(1, 12) == member_state::absent);

    // only an absent peer joins: the run that is there keeps its generation
    HPX_TEST(!m.join(1, 12));
    HPX_TEST_EQ(m.generation(1), std::uint64_t(11));

    // it stays that of the run while it is a member and gone, so that what
    // is left of the run is found by it
    HPX_TEST(m.change(1, member_state::joining, member_state::member));
    HPX_TEST(m.make_gone(1));
    HPX_TEST(!m.join(1, 12));
    HPX_TEST_EQ(m.generation(1), std::uint64_t(11));

    // the next run joins once the peer is absent again
    HPX_TEST(m.change(1, member_state::gone, member_state::absent));
    HPX_TEST(m.join(1, 12));
    HPX_TEST_EQ(m.generation(1), std::uint64_t(12));
    HPX_TEST(m.state_of_run(1, 12) == member_state::joining);
    HPX_TEST(m.state_of_run(1, 11) == member_state::absent);

    // a pe out of range has no run, and no generation
    HPX_TEST_EQ(m.generation(3), std::uint64_t(0));
    HPX_TEST(m.state_of_run(3, 0) == member_state::absent);

    // nor has any pe of a parcelport that isn't enabled
    mailbox::membership<true> const not_enabled;
    HPX_TEST_EQ(not_enabled.generation(0), std::uint64_t(0));
}

// The parcel handler is told which runs of peers became members or stopped
// being members (see reach_report.hpp), once for each change, never this PE.
void test_reach_report()
{
    using tell_list = std::vector<std::tuple<std::size_t, std::uint64_t, bool>>;
    tell_list told;
    auto const tell = [&](std::size_t pe, std::uint64_t generation,
                          bool member) {
        told.emplace_back(pe, generation, member);
    };

    mailbox::membership<true> m(3, 0);
    mailbox::reach_report<true> report(3);

    // what a look tells, after the last one
    auto const look = [&]() {
        told.clear();
        report.run(m, 0, tell);
        return told;
    };

    // the next run of peer 2, which is gone: it joins, and becomes a member
    // if asked to
    auto const rejoin = [&](std::uint64_t generation, bool member) {
        HPX_TEST(m.change(2, member_state::gone, member_state::absent));
        HPX_TEST(m.join(2, generation));
        if (member)
        {
            HPX_TEST(m.change(2, member_state::joining, member_state::member));
        }
    };

    // nothing has changed yet
    HPX_TEST(look().empty());

    // a peer that joins is told once it is a member, and only once
    HPX_TEST(m.join(1, 11));
    HPX_TEST(look().empty());
    HPX_TEST(m.change(1, member_state::joining, member_state::member));
    HPX_TEST((look() == tell_list{{1, 11, true}}));
    HPX_TEST(look().empty());

    // one that leaves is told once it stops being a member
    HPX_TEST(m.make_leaving(1));
    HPX_TEST((look() == tell_list{{1, 11, false}}));

    // a change that comes and goes between two looks isn't told
    HPX_TEST(m.join(2, 21));
    HPX_TEST(m.make_gone(2));
    HPX_TEST(look().empty());

    // A run that was told to be a member is replaced before the next look,
    // by a run that isn't a member yet: the loss is told for the run that
    // was told, not for the one that joins.
    rejoin(22, true);
    HPX_TEST((look() == tell_list{{2, 22, true}}));
    HPX_TEST(m.make_gone(2));
    rejoin(23, false);
    HPX_TEST((look() == tell_list{{2, 22, false}}));

    // A run that leaves and a next run that becomes a member, all between
    // two looks: both are told, the loss first, though the peer is a member
    // at both looks.
    HPX_TEST(m.change(2, member_state::joining, member_state::member));
    HPX_TEST((look() == tell_list{{2, 23, true}}));
    HPX_TEST(m.make_gone(2));
    rejoin(24, true);
    HPX_TEST((look() == tell_list{{2, 23, false}, {2, 24, true}}));

    // a transport whose peers are all there from start to end tells nothing
    told.clear();
    mailbox::membership<false> const all;
    mailbox::reach_report<false> none(3);
    none.run(all, 0, tell);
    HPX_TEST(told.empty());
}

// A disconnect notification names the run it is for: it changes only that
// run, never one that joined on the same pe after it (it may come late). The
// generation is checked in the same step as the state changes; this test
// checks the outcome of a late call, the interleaving itself can't be
// forced here.
void test_change_named_run()
{
    mailbox::membership<true> m(3, 0);
    make_member(m, 1, 11);

    // the wrong run changes nothing
    HPX_TEST(!m.make_leaving(1, 12));
    HPX_TEST(!m.make_gone(1, 12));
    HPX_TEST(m.state(1) == member_state::member);

    // run 11 ends, run 12 joins on the same pe
    HPX_TEST(m.make_leaving(1, 11));
    HPX_TEST(m.state(1) == member_state::leaving);
    HPX_TEST(m.make_gone(1, 11));
    HPX_TEST(m.change(1, member_state::gone, member_state::absent));
    make_member(m, 1, 12);

    // late notifications for run 11 leave run 12 alone
    std::uint64_t const version = m.version();
    HPX_TEST(!m.make_leaving(1, 11));
    HPX_TEST(!m.make_gone(1, 11));
    HPX_TEST(m.state(1) == member_state::member);
    HPX_TEST_EQ(m.version(), version);

    // generation 0 is whichever run is there
    HPX_TEST(m.make_gone(1, 0));
    HPX_TEST(m.state(1) == member_state::gone);

    // a pe out of range is ignored
    HPX_TEST(!m.make_gone(3, 11));
    HPX_TEST(!m.make_leaving(3, 11));
}

// snapshot() gives a peer's state with the generation of the same run.
void test_snapshot()
{
    mailbox::membership<true> m(3, 0);
    auto s = m.snapshot(1);
    HPX_TEST(s.state == member_state::absent);
    HPX_TEST_EQ(s.generation, std::uint64_t(0));

    make_member(m, 1, 11);
    s = m.snapshot(1);
    HPX_TEST(s.state == member_state::member);
    HPX_TEST_EQ(s.generation, std::uint64_t(11));

    // the gone run keeps its generation until the next one joins
    HPX_TEST(m.make_gone(1));
    HPX_TEST(m.change(1, member_state::gone, member_state::absent));
    HPX_TEST(m.join(1, 12));
    s = m.snapshot(1);
    HPX_TEST(s.state == member_state::joining);
    HPX_TEST_EQ(s.generation, std::uint64_t(12));

    // a pe out of range is absent, without a run
    s = m.snapshot(3);
    HPX_TEST(s.state == member_state::absent);
    HPX_TEST_EQ(s.generation, std::uint64_t(0));
}

// Whether a run is reached is decided from one look at the peer: while runs
// come and go on a pe, one that is over is never found to be a member, which
// is what a member that has just joined would make of it if the generation
// and the state were read one after the other.
void test_run_while_others_join()
{
    mailbox::membership<true> m(2, 0);
    std::atomic<bool> stop(false);

    // The last run known to be over. Its generation is stored after the peer
    // is absent, and generations only grow.
    std::atomic<std::uint64_t> over(0);

    std::atomic<bool> started(false);
    std::thread reader([&] {
        started.store(true, std::memory_order_release);
        std::uint64_t wrong = 0;
        while (!stop.load(std::memory_order_acquire))
        {
            std::uint64_t const generation =
                over.load(std::memory_order_acquire);
            if (generation != 0 &&
                m.state_of_run(1, generation) != member_state::absent)
            {
                ++wrong;
            }
        }
        HPX_TEST_EQ(wrong, std::uint64_t(0));
    });

    while (!started.load(std::memory_order_acquire))
    {
        std::this_thread::yield();
    }
    for (std::uint64_t generation = 1; generation != 100000; ++generation)
    {
        m.join(1, generation);
        m.change(1, member_state::joining, member_state::member);
        m.make_gone(1, generation);
        m.change(1, member_state::gone, member_state::absent);
        over.store(generation, std::memory_order_release);
    }
    stop.store(true, std::memory_order_release);
    reader.join();
}

// Two threads that tell of different runs of an absent peer: one of them
// joins, and the generation is that one's, whatever the other one did.
void test_concurrent_joins()
{
    mailbox::membership<true> m(2, 0);
    std::uint64_t wrong = 0;
    for (std::uint64_t i = 0; i != 2000; ++i)
    {
        std::uint64_t const first = 2 * i + 1;
        std::uint64_t const second = 2 * i + 2;

        std::atomic<int> ready(0);
        bool joined = false;
        auto const join = [&](std::uint64_t const generation) {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (ready.load(std::memory_order_acquire) != 2)
            {
                std::this_thread::yield();
            }
            return m.join(1, generation);
        };
        std::thread other([&] { joined = join(second); });
        bool const won = join(first);
        other.join();

        if (won == joined || m.generation(1) != (won ? first : second))
        {
            ++wrong;
        }
        m.make_gone(1);
        m.change(1, member_state::gone, member_state::absent);
    }
    HPX_TEST_EQ(wrong, std::uint64_t(0));
}

// The work is done once for a version, again if it says that it isn't
// finished, and by one thread at a time. A thread that comes back to the gate
// from inside of the work leaves again (e.g. a handler that progresses the
// transport).
void test_version_gate()
{
    mailbox::version_gate gate;
    int num_runs = 0;
    auto const count = [&](bool const finished) {
        return [&num_runs, finished] {
            ++num_runs;
            return finished;
        };
    };

    // version 0 is that of the start: nothing has changed
    gate.run(0, count(true));
    HPX_TEST_EQ(num_runs, 0);

    gate.run(1, count(false));
    gate.run(1, count(true));
    HPX_TEST_EQ(num_runs, 2);
    gate.run(1, count(true));
    HPX_TEST_EQ(num_runs, 2);

    // while the work for version 2 is done nobody else does any
    gate.run(2, [&] {
        gate.run(3, count(true));
        std::thread([&] { gate.run(3, count(true)); }).join();
        return true;
    });
    HPX_TEST_EQ(num_runs, 2);

    gate.run(3, count(true));
    HPX_TEST_EQ(num_runs, 3);

    // work that throws isn't finished, and the gate is open again
    bool caught = false;
    try
    {
        gate.run(4, []() -> bool { throw std::runtime_error("test"); });
    }
    catch (std::runtime_error const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    gate.run(4, count(true));
    HPX_TEST_EQ(num_runs, 4);
}

void test_names()
{
    HPX_TEST_EQ(std::string(mailbox::name(member_state::absent)), "absent");
    HPX_TEST_EQ(std::string(mailbox::name(member_state::joining)), "joining");
    HPX_TEST_EQ(std::string(mailbox::name(member_state::member)), "member");
    HPX_TEST_EQ(std::string(mailbox::name(member_state::leaving)), "leaving");
    HPX_TEST_EQ(std::string(mailbox::name(member_state::gone)), "gone");
}

int main()
{
    test_start();
    test_not_enabled();
    test_join_and_leave();
    test_first_news_wins();
    test_reachable_and_version();
    test_make_leaving();
    test_make_gone();
    test_generations();
    test_reach_report();
    test_change_named_run();
    test_snapshot();
    test_run_while_others_join();
    test_concurrent_joins();
    test_version_gate();
    test_names();
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
