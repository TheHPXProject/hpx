//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Ending and starting over a peer, for a mailbox parcelport whose peers come
// and go. A peer that leaves is read until it has sent everything: in shared
// memory nothing tells the receiver that a sender has stopped, as a closed
// connection does. A new run of a peer has the rank, and with it the memory,
// of the earlier one, and the counters of the pair still count what was
// exchanged with that one (see membership.hpp). Connection-based parcelports
// (TCP) need neither: a peer that leaves closes its connections, a new run of
// a peer has a new one.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/parcelport_mailbox/membership.hpp>
#include <hpx/parcelport_mailbox/version_gate.hpp>

#include <cstddef>

namespace hpx::parcelset::policies::mailbox {

    // A peer that leaves (HPX has disconnected it, see membership::
    // make_leaving) becomes gone once it has sent all it will send (the
    // transport tells) and all of that has been read, so that what it sent
    // last isn't lost (e.g. the answers that hpx::disconnect still sends).
    // The receive reservation of the peer is held while looking, so that no
    // message from it is being read and no new one starts. Returns false if
    // a peer still leaves: it is to be looked at again. A peer that leaves
    // and has died (hpx::force_disconnect) never finishes: it becomes gone by
    // what the transport learns about it otherwise (e.g. its heartbeat).
    //
    // gate(f) runs f, which calls the transport (received_all progresses
    // it), as the transport allows: under the lock that serializes
    // progress() if it allows only one thread at a time (see
    // parcelport_base::reset_peers). It returns false if it didn't run f
    // (another thread was in the transport): the peer is looked at again.
    template <typename Mailboxes, typename Receiver, typename Gate>
    bool finish_leaving_peers(
        Mailboxes& mailboxes, Receiver& receiver, Gate&& gate)
    {
        auto& members = mailboxes.get_membership();
        bool settled = true;
        for (std::size_t pe = 0; pe != mailboxes.num_pes(); ++pe)
        {
            if (members.state(pe) != member_state::leaving)
            {
                continue;
            }

            int const p = static_cast<int>(pe);
            bool all = false;
            gate([&] {
                if (mailboxes.peer_finished(pe) && receiver.try_reserve(p))
                {
                    all = mailboxes.received_all(pe);
                    if (all)
                    {
                        // fails if something else made it gone meanwhile
                        members.change(
                            pe, member_state::leaving, member_state::gone);
                    }
                    receiver.release(p);
                }
            });
            settled = settled && all;
        }
        return settled;
    }

    // A peer that is gone (e.g. as a new run of it has greeted this one) is
    // started over, so that its new run can become a member: once its old
    // run can't write here anymore and no message to or from it is in
    // progress (both reservations of the peer are held), its counters are
    // reset (mailbox_array::reset_pair) and it is absent again, which the
    // transport sees and answers it. Returns false if a peer is left whose
    // run or messages haven't stopped yet: it is to be tried again.
    //
    // on_reset(pe) is called for each peer that is started over, after its
    // reservations are released and before it is absent: what still waits
    // to be sent to it never will be (see parcelport_base::fail_parcels_to).
    //
    // gate(f) as for finish_leaving_peers: what calls the transport
    // (peer_stopped, reset_pair) runs inside of it, on_reset outside, as it
    // completes parcels, whose handlers may suspend or send more.
    template <typename Mailboxes, typename Sender, typename Receiver,
        typename Gate, typename OnReset>
    bool reset_gone_peers(Mailboxes& mailboxes, Sender& sender,
        Receiver& receiver, Gate&& gate, OnReset&& on_reset)
    {
        auto& members = mailboxes.get_membership();
        bool settled = true;
        for (std::size_t pe = 0; pe != mailboxes.num_pes(); ++pe)
        {
            if (members.state(pe) != member_state::gone)
            {
                continue;
            }

            // Not before the old run can't write here anymore (see
            // mailbox_array::peer_stopped): a write of it that arrives after
            // the reset would change the counters the next run starts from.
            // Being gone says only that nothing is exchanged with it (e.g.
            // HPX has disconnected it, also when its stop timed out).
            int const p = static_cast<int>(pe);
            bool reset = false;
            gate([&] {
                if (!mailboxes.peer_stopped(pe) || !sender.try_reserve(p))
                {
                    return;
                }
                if (!receiver.try_reserve(p))
                {
                    sender.release(p);
                    return;
                }

                mailboxes.reset_pair(pe);

                receiver.release(p);
                sender.release(p);
                reset = true;
            });
            settled = settled && reset;
            if (!reset)
            {
                continue;
            }

            // What the old run left queued is completed while the peer is
            // still gone, before the transport may answer a new run of it
            // (absent, below): the queue of a peer is found by its rank, so
            // a parcel to a new run, put once that run has joined, would be
            // failed with the old run's. Nothing is queued for the old run
            // meanwhile that would stay: the peer isn't reachable, a parcel
            // to it fails when it looks for a connection. Nor are its
            // counters used once the reservations are released: no sender
            // or receiver uses those of a peer that isn't reachable.
            on_reset(pe);
            members.change(pe, member_state::gone, member_state::absent);
        }
        return settled;
    }

    // When to end and start peers over: called by whoever progresses the
    // transport (parcelport_base::progress_gated). Dynamic is false for a
    // transport whose peers are all there from start to end: nothing is
    // kept or done then.
    template <bool Dynamic>
    class peer_reset
    {
    public:
        template <typename Mailboxes, typename Sender, typename Receiver,
            typename Gate, typename OnReset>
        static constexpr void run(
            Mailboxes&, Sender&, Receiver&, Gate&&, OnReset&&) noexcept
        {
        }
    };

    template <>
    class peer_reset<true>
    {
    public:
        // Looks at the states only when they have changed since all peers
        // that left were ended and all gone peers started over (see
        // version_gate). While a peer leaves, or is gone and its run hasn't
        // stopped, it looks every time: that it has finished or stopped is
        // no change of a state. on_reset and gate as for reset_gone_peers.
        template <typename Mailboxes, typename Sender, typename Receiver,
            typename Gate, typename OnReset>
        void run(Mailboxes& mailboxes, Sender& sender, Receiver& receiver,
            Gate&& gate, OnReset&& on_reset) noexcept
        {
            gate_.run(mailboxes.get_membership().version(), [&] {
                // the peers that have finished leaving are gone, and are
                // started over in the same pass
                bool const left =
                    finish_leaving_peers(mailboxes, receiver, gate);
                return reset_gone_peers(
                           mailboxes, sender, receiver, gate, on_reset) &&
                    left;
            });
        }

    private:
        version_gate gate_;
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
