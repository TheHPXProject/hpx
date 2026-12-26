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
          : told_member_(num_pes, false)
        {
        }

        // Calls tell(pe, member) for each peer whose being a member has
        // changed since it was last told, except my_pe. Looks only when the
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

            for (std::size_t pe = 0; pe != told_member_.size(); ++pe)
            {
                if (pe == my_pe)
                {
                    continue;
                }
                bool const member = members.is_member(pe);
                if (member != told_member_[pe])
                {
                    told_member_[pe] = member;
                    tell(pe, member);
                }
            }
        }

    private:
        std::mutex mtx_;
        std::atomic<std::uint64_t> told_version_{0};

        // what was told last for each peer: guarded by mtx_
        std::vector<bool> told_member_;
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
