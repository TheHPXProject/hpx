//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/modules/serialization.hpp>

#include <cstdint>
#include <ostream>

namespace hpx::parcelset::policies::shm {

    // The memory a locality shares with others: a random number, written
    // into the header of the directory of its application when the directory
    // is made (see slot_directory). Localities that see the same directory
    // have the same one; those on other nodes, or in another container on
    // the same machine (with a /dev/shm of its own), have another one. All
    // 0 in a process that doesn't use the parcelport.
    struct node_id
    {
        std::uint64_t high = 0;
        std::uint64_t low = 0;

        friend constexpr bool operator==(
            node_id const& lhs, node_id const& rhs) noexcept
        {
            return lhs.high == rhs.high && lhs.low == rhs.low;
        }
        friend constexpr bool operator<(
            node_id const& lhs, node_id const& rhs) noexcept
        {
            return lhs.high < rhs.high ||
                (lhs.high == rhs.high && lhs.low < rhs.low);
        }
    };

    // The node of this process, as its directory says (see
    // node_segments::init).
    node_id this_node() noexcept;

    // The slot of a locality in the directory of its application on its node
    // (its rank), the generation of the run in it (see node_segments), which
    // tells the runs in a slot apart, and the node. A run that ends leaves its
    // locality behind (in the others' AGAS caches, in parcels still on their
    // way): with the generation, nothing meant for it is taken for the next
    // run in the same slot. Generation 0 stands for whichever run is there.
    // The localities of an application on another node have slots of their
    // own, in a directory of their own: with the node, none of them is taken
    // for one here (see parcelport::can_connect).
    class locality
    {
    public:
        // an empty locality, to load one into
        locality() noexcept = default;

        // of a run on this node
        explicit locality(std::int32_t const rank) noexcept
          : node_(this_node())
          , rank_(rank)
        {
        }
        locality(
            std::int32_t const rank, std::uint64_t const generation) noexcept
          : generation_(generation)
          , node_(this_node())
          , rank_(rank)
        {
        }

        [[nodiscard]] constexpr std::int32_t rank() const noexcept
        {
            return rank_;
        }
        [[nodiscard]] constexpr std::uint64_t generation() const noexcept
        {
            return generation_;
        }
        [[nodiscard]] constexpr node_id const& node() const noexcept
        {
            return node_;
        }
        [[nodiscard]] static constexpr char const* type() noexcept
        {
            return "shm";
        }
        [[nodiscard]] explicit constexpr operator bool() const noexcept
        {
            return rank_ != -1;
        }

        void save(serialization::output_archive& ar) const
        {
            ar << rank_ << generation_ << node_.high << node_.low;
        }
        void load(serialization::input_archive& ar)
        {
            ar >> rank_ >> generation_ >> node_.high >> node_.low;
        }

    private:
        friend constexpr bool operator==(
            locality const& lhs, locality const& rhs) noexcept
        {
            // a run, not only a slot: the connections and the queued parcels
            // of the parcelport are kept per run
            return lhs.rank_ == rhs.rank_ &&
                lhs.generation_ == rhs.generation_ && lhs.node_ == rhs.node_;
        }
        friend constexpr bool operator<(
            locality const& lhs, locality const& rhs) noexcept
        {
            if (lhs.rank_ != rhs.rank_)
                return lhs.rank_ < rhs.rank_;
            if (lhs.generation_ != rhs.generation_)
                return lhs.generation_ < rhs.generation_;
            return lhs.node_ < rhs.node_;
        }
        friend std::ostream& operator<<(std::ostream& os, locality const& loc);

        // the largest members first: no padding between them
        std::uint64_t generation_ = 0;
        node_id node_;
        std::int32_t rank_ = -1;
    };
}    // namespace hpx::parcelset::policies::shm

#endif
