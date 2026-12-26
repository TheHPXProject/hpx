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

#include <hpx/parcelport_mailbox/membership.hpp>
#include <hpx/parcelport_mailbox/version_gate.hpp>

#include <cstddef>
#include <cstdint>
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

        // Calls tell(pe, generation, member) for each run of a peer, except
        // my_pe, that has become a member or stopped being one since it was
        // last told. A run is named by its generation (see
        // membership::generation): its loss is told with the generation
        // told at its gain, also if the peer's next run has joined
        // meanwhile, and a peer whose run was replaced between two looks is
        // told both, the loss first, though it is a member at both. Looks
        // only when the states have changed (see membership::version), one
        // thread at a time, and costs a load otherwise. By whoever
        // progresses the transport (see parcelport_base::reset_peers).
        template <typename Membership, typename Tell>
        void run(
            Membership const& members, std::size_t const my_pe, Tell&& tell)
        {
            gate_.run(members.version(), [&] {
                for (std::size_t pe = 0; pe != told_generation_.size(); ++pe)
                {
                    if (pe == my_pe)
                    {
                        continue;
                    }
                    // the state and the generation of the same run (see
                    // membership::snapshot)
                    run_state const now = members.snapshot(pe);
                    std::uint64_t const generation =
                        now.state == member_state::member ? now.generation : 0;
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
                return true;    // all told as of the version read before
            });
        }

    private:
        // looks only when the states have changed, one thread at a time
        version_gate gate_;

        // for each peer, the generation of the run that was told to be a
        // member, 0 if none (a generation is never 0): guarded by gate_
        std::vector<std::uint64_t> told_generation_;
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
