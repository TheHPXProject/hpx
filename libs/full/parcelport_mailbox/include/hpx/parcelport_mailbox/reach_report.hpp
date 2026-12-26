//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Telling the parcel handler which peers a mailbox parcelport whose peers come
// and go can reach. The parcel handler chooses the parcelport for a locality
// once and keeps the choice (parcelhandler::reachability_changed): a peer that
// becomes a member after it was first addressed would keep the parcelport
// chosen before (e.g. TCP), and one that stops being a member before HPX
// disconnects it would keep this one.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace hpx::parcelset::policies::mailbox {

    // Dynamic is false for a transport whose peers are all there from start
    // to end: every peer is reachable all the time, nothing is kept or told.
    template <bool Dynamic>
    class reach_report
    {
    public:
        constexpr explicit reach_report(std::size_t) noexcept {}

        template <typename Membership, typename Tell>
        static constexpr void run(Membership const&, std::size_t, Tell&&)
        {
        }
    };

    template <>
    class reach_report<true>
    {
    public:
        explicit reach_report(std::size_t const num_pes)
          : told_generation_(num_pes, 0)
        {
        }

        // Calls tell(pe, generation, member) for each run of a peer that
        // has become a member, or stopped being one, since it was last
        // told, except for my_pe. A run is told by its generation (see
        // membership::generation): that a run stopped being a member is
        // told with the generation that was told when it became one, also
        // if the next run of the peer has joined meanwhile, and a next run
        // that is a member already is told as well, also if the earlier one
        // left in between two looks (the member flag alone wouldn't have
        // changed). The loss is told before the gain. Looks only when the
        // states have changed (see membership::version), one thread at a
        // time, and costs a load otherwise. By whoever progresses the
        // transport (see parcelport_base::reset_peers).
        template <typename Membership, typename Tell>
        void run(
            Membership const& members, std::size_t const my_pe, Tell&& tell)
        {
            std::uint64_t const version = members.version();
            if (version == told_version_.load(std::memory_order_relaxed))
            {
                return;
            }

            std::unique_lock l(mtx_, std::try_to_lock);
            if (!l.owns_lock())
            {
                return;
            }

            // Before looking: a state that changes while this looks changes
            // the version again, and is looked at next time.
            told_version_.store(version, std::memory_order_relaxed);

            for (std::size_t pe = 0; pe != told_generation_.size(); ++pe)
            {
                if (pe == my_pe)
                {
                    continue;
                }
                // The generation of a member is that of its run: it is
                // stored before the run joins (see membership::join) and
                // doesn't change while the run is a member.
                std::uint64_t const generation =
                    members.is_member(pe) ? members.generation(pe) : 0;
                std::uint64_t const told = told_generation_[pe];
                if (generation == told)
                {
                    continue;
                }
                told_generation_[pe] = generation;
                if (told != 0)
                {
                    tell(pe, told, false);
                }
                if (generation != 0)
                {
                    tell(pe, generation, true);
                }
            }
        }

    private:
        std::mutex mtx_;
        std::atomic<std::uint64_t> told_version_{0};

        // for each peer, the generation of the run that was told to be a
        // member, 0 if none (a generation is never 0): guarded by mtx_
        std::vector<std::uint64_t> told_generation_;
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
