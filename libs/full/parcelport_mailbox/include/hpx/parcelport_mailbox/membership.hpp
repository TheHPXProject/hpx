//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Which of the other PEs a mailbox parcelport exchanges messages with. With a
// transport whose PEs all start together and stay until the end (GASNet-EX,
// OpenSHMEM) that is every PE, always. A transport whose PEs may join a
// running application, leave it or die (the Blackhole parcelport, whose nodes
// come and go while the host stays) keeps the state of each peer here.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace hpx::parcelset::policies::mailbox {

    // The state of a peer, as this PE sees it. The memory layout is sized for
    // every PE the application may have; the state says which of them take
    // part. A peer goes through
    //
    //     absent -> joining -> member -> leaving -> gone -> absent
    //
    // and from joining or member directly to gone if it dies or is refused.
    // Once gone, its slot is absent again only when nothing it wrote can still
    // arrive, and it may then join again with a new generation.
    enum class member_state : std::uint8_t
    {
        absent,     // not running, or not known yet
        joining,    // its generation was seen, the handshake isn't over
        member,     // messages are exchanged with it
        leaving,    // it leaves: nothing new is sent to it, its pages are read
        gone,       // it has left or died, nothing is exchanged with it
    };

    // for diagnostics
    constexpr char const* name(member_state const s) noexcept
    {
        switch (s)
        {
        case member_state::absent:
            return "absent";
        case member_state::joining:
            return "joining";
        case member_state::member:
            return "member";
        case member_state::leaving:
            return "leaving";
        case member_state::gone:
            return "gone";
        }
        return "unknown";
    }

    // Whether a peer may go from one state to the other, see member_state.
    constexpr bool allowed_change(
        member_state const from, member_state const to) noexcept
    {
        switch (from)
        {
        case member_state::absent:
            return to == member_state::joining;
        case member_state::joining:
            return to == member_state::member || to == member_state::gone;
        case member_state::member:
            return to == member_state::leaving || to == member_state::gone;
        case member_state::leaving:
            return to == member_state::gone;
        case member_state::gone:
            return to == member_state::absent;
        }
        return false;
    }

    // The states of all peers. Dynamic is false for a transport whose PEs are
    // all there from start to end: every peer is a member then, and nothing
    // is stored or checked, so that its fast path doesn't change.
    template <bool Dynamic>
    class membership;

    template <>
    class membership<false>
    {
    public:
        static constexpr bool dynamic = false;

        membership() = default;
        constexpr membership(std::size_t, std::size_t) noexcept {}

        static constexpr member_state state(std::size_t) noexcept
        {
            return member_state::member;
        }

        static constexpr bool is_member(std::size_t) noexcept
        {
            return true;
        }

        static constexpr bool reachable(std::size_t) noexcept
        {
            return true;
        }
    };

    template <>
    class membership<true>
    {
    public:
        static constexpr bool dynamic = true;

        // of a parcelport that isn't enabled: nobody is a member
        membership() = default;

        // All peers are absent at first. This PE is a member of its own
        // application from the start and stays one: it doesn't watch itself
        // leave.
        membership(std::size_t const num_pes, std::size_t const my_pe)
          : num_pes_(num_pes)
          , my_pe_(my_pe)
          , states_(std::make_unique<std::atomic<member_state>[]>(num_pes))
          , generations_(
                std::make_unique<std::atomic<std::uint64_t>[]>(num_pes))
        {
            HPX_ASSERT(my_pe < num_pes);
            for (std::size_t pe = 0; pe != num_pes; ++pe)
            {
                states_[pe].store(
                    pe == my_pe ? member_state::member : member_state::absent,
                    std::memory_order_relaxed);
            }
        }

        // Acquire: what was set up for a peer before it was given this state
        // (e.g. its counters reset, once it is a member) is seen once the
        // state is.
        member_state state(std::size_t const pe) const noexcept
        {
            HPX_ASSERT(pe < num_pes_);
            return states_[pe].load(std::memory_order_acquire);
        }

        // The parcelport is asked this for each destination it is to reach
        // (can_connect), a pe out of range is no member either.
        bool is_member(std::size_t const pe) const noexcept
        {
            return pe < num_pes_ && state(pe) == member_state::member;
        }

        // Whether pages and credits are still exchanged with a peer: with a
        // member, and with one that leaves until it is gone. Messages to and
        // from any other peer stop where they are.
        bool reachable(std::size_t const pe) const noexcept
        {
            member_state const s = state(pe);
            return s == member_state::member || s == member_state::leaving;
        }

        // Counts the changes of any state: whoever acts on the states (see
        // peer_reset in peer_reset.hpp) looks at them again only when this
        // has changed.
        std::uint64_t version() const noexcept
        {
            return version_.load(std::memory_order_acquire);
        }

        // Moves a peer from one state to the next. Returns false if it isn't
        // in state 'from' (anymore): several sources may tell the same news
        // (e.g. that a peer died), and the first one wins. Release: whoever
        // sees the new state also sees what was done for it before this call.
        bool change(std::size_t const pe, member_state from,
            member_state const to) noexcept
        {
            HPX_ASSERT(pe < num_pes_);
            HPX_ASSERT(allowed_change(from, to));
            if (!states_[pe].compare_exchange_strong(from, to,
                    std::memory_order_acq_rel, std::memory_order_acquire))
            {
                return false;
            }
            version_.fetch_add(1, std::memory_order_release);
            return true;
        }

        // The generation of a peer's run: a number that tells its runs
        // apart, never 0 (for the Blackhole parcelport, its token). It is
        // that of the run that joined last, and stays while that run leaves
        // and is gone, until the next run joins: what is left of the old run
        // is found by it (see parcelport_base::fail_parcels_to). 0 for a
        // peer that has never joined, and for a pe out of range (also every
        // pe of a parcelport that isn't enabled, which still says where it
        // is). This PE's own generation is set by the transport while it
        // allocates (set_my_generation).
        std::uint64_t generation(std::size_t const pe) const noexcept
        {
            return pe < num_pes_ ?
                generations_[pe].load(std::memory_order_acquire) :
                0;
        }

        // Whether a locality of the given generation is the run of a peer
        // that is there now (or was last). Generation 0 stands for the run
        // that is there, whichever it is: it is used for a locality whose
        // generation can't be known yet (the AGAS locality, which a
        // locality reaches before it has registered). A pe out of range
        // has no run.
        bool is_run(
            std::size_t const pe, std::uint64_t const generation) const noexcept
        {
            return pe < num_pes_ &&
                (generation == 0 || generation == this->generation(pe));
        }

        // Called by the transport once, while it allocates, before the
        // parcelport says where this PE is (its locality carries the
        // generation, see parcelport_base::here).
        void set_my_generation(std::uint64_t const generation) noexcept
        {
            HPX_ASSERT(generation != 0);
            generations_[my_pe_].store(generation, std::memory_order_release);
        }

        // A new run of a peer starts to join: absent -> joining, with its
        // generation. Returns false if the peer isn't absent: an earlier run
        // isn't over yet, or the same news was told first. The generation is
        // stored before the state changes, so whoever sees it joining sees
        // the generation as well; an absent peer's generation is used by
        // nobody (what was left of its earlier run is completed before it
        // is absent, see reset_gone_peers).
        bool join(std::size_t const pe, std::uint64_t const generation) noexcept
        {
            HPX_ASSERT(pe < num_pes_ && pe != my_pe_ && generation != 0);
            if (state(pe) != member_state::absent)
            {
                return false;
            }
            generations_[pe].store(generation, std::memory_order_release);
            return change(pe, member_state::absent, member_state::joining);
        }

        // A peer that HPX has disconnected (hpx::disconnect, or
        // hpx::force_disconnect): a member becomes leaving, nothing new is
        // sent to it, but what it still sends is read until it has finished
        // (see finish_leaving_peers in peer_reset.hpp). After
        // hpx::disconnect it still answers the calls it received, as the
        // runtime's stop does. A joining peer has exchanged nothing yet and
        // becomes gone at once. Returns whether this call changed its state:
        // false if it was leaving, gone or absent already. A pe out of range
        // is ignored.
        bool make_leaving(std::size_t const pe) noexcept
        {
            if (pe >= num_pes_)
            {
                return false;
            }
            member_state s = states_[pe].load(std::memory_order_acquire);
            while (s == member_state::member || s == member_state::joining)
            {
                member_state const to = s == member_state::member ?
                    member_state::leaving :
                    member_state::gone;
                // on failure s is the state that came in between
                if (states_[pe].compare_exchange_weak(s, to,
                        std::memory_order_acq_rel, std::memory_order_acquire))
                {
                    version_.fetch_add(1, std::memory_order_release);
                    return true;
                }
            }
            return false;
        }

        // Makes a peer gone that is joining, a member or leaving: someone
        // has learned that its run is over (HPX has disconnected it, its
        // heartbeat has stopped, a new run of it has greeted this one).
        // Returns whether this call made it gone: false if it was gone or
        // absent already, or another source told the same news first. A pe
        // out of range is ignored, it was never a peer.
        bool make_gone(std::size_t const pe) noexcept
        {
            if (pe >= num_pes_)
            {
                return false;
            }
            member_state s = states_[pe].load(std::memory_order_acquire);
            while (s == member_state::joining || s == member_state::member ||
                s == member_state::leaving)
            {
                // on failure s is the state that came in between, and the
                // loop looks at that one
                if (states_[pe].compare_exchange_weak(s, member_state::gone,
                        std::memory_order_acq_rel, std::memory_order_acquire))
                {
                    version_.fetch_add(1, std::memory_order_release);
                    return true;
                }
            }
            return false;
        }

    private:
        std::size_t num_pes_ = 0;
        std::size_t my_pe_ = 0;

        // std::atomic can't be moved, so not a std::vector; written by
        // whoever learns about a peer, read by every thread that sends
        std::unique_ptr<std::atomic<member_state>[]> states_;

        // see generation(); written by the transport when a peer joins, read
        // by every thread that sends
        std::unique_ptr<std::atomic<std::uint64_t>[]> generations_;

        std::atomic<std::uint64_t> version_{0};
    };

    // Whether a locality names the run of its peer that is there now (or
    // was last): of a transport whose peers come and go, its generation is
    // that of the rank's current run, or 0 for whichever run is there (see
    // membership::is_run). The locality of a run that has ended still names
    // the same rank: a connection, a parcel or a disconnect notification for
    // it must not reach the next run. Always true without dynamic
    // membership, whose localities have no generation.
    template <typename Membership, typename Locality>
    bool is_current_run(
        Membership const& members, Locality const& locality) noexcept
    {
        if constexpr (Membership::dynamic)
        {
            return locality.rank() >= 0 &&
                members.is_run(static_cast<std::size_t>(locality.rank()),
                    locality.generation());
        }
        else
        {
            return true;
        }
    }
}    // namespace hpx::parcelset::policies::mailbox

#endif
