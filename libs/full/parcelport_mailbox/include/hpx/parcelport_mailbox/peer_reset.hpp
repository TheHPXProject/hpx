//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Starting a peer over, for a mailbox parcelport whose peers come and go: a
// new run of a peer has the rank, and with it the memory, of the earlier one,
// and the counters of the pair still count what was exchanged with that one
// (see membership.hpp). Connection-based parcelports (TCP) don't need this: a
// new run of a peer has a new connection.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/parcelport_mailbox/membership.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace hpx::parcelset::policies::mailbox {

    // A peer that is gone (e.g. as a new run of it has greeted this one) is
    // started over, so that its new run can become a member. Its messages
    // stop where they are (see membership::reachable); once no message to or
    // from it is in progress, its counters are reset (mailbox_array::
    // reset_pair) and it is absent again, which the transport sees and
    // answers it. Both reservations of the peer are held meanwhile, so that
    // no sender or receiver uses its counters. Returns false if a peer is
    // left whose messages haven't stopped yet: it is to be tried again.
    template <typename Mailboxes, typename Sender, typename Receiver>
    bool reset_gone_peers(
        Mailboxes& mailboxes, Sender& sender, Receiver& receiver)
    {
        auto& members = mailboxes.get_membership();
        bool settled = true;
        for (std::size_t pe = 0; pe != mailboxes.num_pes(); ++pe)
        {
            if (members.state(pe) != member_state::gone)
            {
                continue;
            }

            int const p = static_cast<int>(pe);
            if (!sender.try_reserve(p))
            {
                settled = false;
                continue;
            }
            if (!receiver.try_reserve(p))
            {
                sender.release(p);
                settled = false;
                continue;
            }

            mailboxes.reset_pair(pe);
            members.change(pe, member_state::gone, member_state::absent);

            receiver.release(p);
            sender.release(p);
        }
        return settled;
    }

    // When to start peers over: called by whoever progresses the transport
    // (parcelport_base::progress_gated). Dynamic is false for a transport
    // whose peers are all there from start to end: nothing is kept or done
    // then.
    template <bool Dynamic>
    class peer_reset
    {
    public:
        template <typename Mailboxes, typename Sender, typename Receiver>
        static constexpr void run(Mailboxes&, Sender&, Receiver&) noexcept
        {
        }
    };

    template <>
    class peer_reset<true>
    {
    public:
        // Looks at the states only when they have changed since all gone
        // peers were started over, one thread at a time, and costs a load
        // otherwise.
        template <typename Mailboxes, typename Sender, typename Receiver>
        void run(
            Mailboxes& mailboxes, Sender& sender, Receiver& receiver) noexcept
        {
            std::uint64_t const version =
                mailboxes.get_membership().version();
            if (version == settled_version_.load(std::memory_order_relaxed))
            {
                return;
            }

            std::unique_lock l(mtx_, std::try_to_lock);
            if (!l.owns_lock())
            {
                return;
            }

            if (reset_gone_peers(mailboxes, sender, receiver))
            {
                settled_version_.store(version, std::memory_order_relaxed);
            }
        }

    private:
        std::mutex mtx_;
        std::atomic<std::uint64_t> settled_version_{0};
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
