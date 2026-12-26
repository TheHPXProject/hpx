//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/collectives/config/defines.hpp>
#include <hpx/collectives/detail/engine/schedule.hpp>
#include <hpx/modules/errors.hpp>

#include <bit>
#include <cstdint>

namespace hpx::collectives::detail::engine {

    namespace {

        void validate_site(std::uint32_t num_sites, std::uint32_t this_site,
            char const* op_name)
        {
            if (num_sites > 0 && this_site >= num_sites)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                    "this_site must be less than num_sites");
            }
        }

        void validate_root(
            std::uint32_t num_sites, std::uint32_t root, char const* op_name)
        {
            if (num_sites > 0 && root >= num_sites)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                    "root must be less than num_sites");
            }
        }
    }    // namespace

    program recursive_multiplying(
        std::uint32_t num_sites, std::uint32_t this_site, std::uint32_t radix)
    {
        if (radix < 2)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "engine::recursive_multiplying", "radix must be at least two");
        }
        validate_site(num_sites, this_site, "engine::recursive_multiplying");

        program p{num_sites, this_site, 0, {}};
        if (num_sites <= 1)
        {
            return p;
        }

        bool const single_round = radix >= num_sites;
        std::uint32_t core = 1;
        if (single_round)
        {
            core = num_sites;
        }
        else
        {
            while (core <= num_sites / radix)
            {
                core *= radix;
            }
        }
        std::uint32_t const group = single_round ? num_sites : radix;

        auto rep_of = [num_sites, core](std::uint32_t c) noexcept {
            return static_cast<std::uint32_t>(
                (std::uint64_t(c) * std::uint64_t(num_sites)) /
                std::uint64_t(core));
        };

        std::uint32_t my_core = static_cast<std::uint32_t>(
            (std::uint64_t(this_site) * std::uint64_t(core)) /
            std::uint64_t(num_sites));
        while (my_core + 1 < core && rep_of(my_core + 1) <= this_site)
        {
            ++my_core;
        }
        std::uint32_t const my_rep = rep_of(my_core);
        std::uint32_t const next_rep =
            (my_core + 1 < core) ? rep_of(my_core + 1) : num_sites;
        bool const is_core = (this_site == my_rep);

        // Excess sites fold into the lowest rank of their contiguous block so
        // every core representative holds an ordered sub-interval reduction.
        if (core < num_sites)
        {
            step st{};
            if (!is_core)
            {
                st.send_to.push_back(my_rep);
            }
            else
            {
                for (std::uint32_t e = my_rep + 1; e < next_rep; ++e)
                {
                    st.recv_from.push_back(e);
                }
                if (!st.recv_from.empty())
                {
                    st.combine = combine_kind::reduce;
                }
            }
            p.rounds.push_back(HPX_MOVE(st));
        }

        // Core representatives exchange within radix groups in increasing rank
        // order; non-core sites retain an idle step to keep round indices
        // aligned.
        for (std::uint32_t stride = 1; stride < core;)
        {
            step st{};
            if (is_core)
            {
                std::uint32_t const block = stride * group;
                std::uint32_t const group_base = (my_core / block) * block;
                std::uint32_t const offset = my_core % stride;
                std::uint32_t const my_digit = (my_core / stride) % group;
                for (std::uint32_t d = 0; d < group; ++d)
                {
                    if (d != my_digit)
                    {
                        std::uint32_t const peer_core =
                            group_base + d * stride + offset;
                        std::uint32_t const peer = rep_of(peer_core);
                        st.send_to.push_back(peer);
                        st.recv_from.push_back(peer);
                    }
                }
                st.combine = combine_kind::reduce;
            }
            p.rounds.push_back(HPX_MOVE(st));

            if (stride > (core - 1) / group)
            {
                break;
            }
            stride *= group;
        }

        // Return the combined value from each core representative to the
        // excess sites in its contiguous block.
        if (core < num_sites)
        {
            step st{};
            if (is_core)
            {
                for (std::uint32_t e = my_rep + 1; e < next_rep; ++e)
                {
                    st.send_to.push_back(e);
                }
            }
            else
            {
                st.recv_from.push_back(my_rep);
                st.combine = combine_kind::take;
            }
            p.rounds.push_back(HPX_MOVE(st));
        }

        return p;
    }

    program binomial_broadcast(
        std::uint32_t num_sites, std::uint32_t this_site, std::uint32_t root)
    {
        validate_site(num_sites, this_site, "engine::binomial_broadcast");
        validate_root(num_sites, root, "engine::binomial_broadcast");

        program p{num_sites, this_site, root, {}};
        if (num_sites <= 1)
        {
            return p;
        }

        // Halve the contiguous range [first, last) that holds this_site. The
        // owner of a range already has the value and sends it to the first
        // site of the other half, so each later message stays in its range.
        std::uint32_t first = 0;
        std::uint32_t last = num_sites;
        std::uint32_t owner = root;

        for (std::uint32_t half = std::bit_floor(num_sites - 1); half != 0;
            half >>= 1U)
        {
            step st{};
            if (last - first > half)
            {
                std::uint32_t const mid = first + half;
                std::uint32_t const peer = owner < mid ? mid : first;

                if (this_site == owner)
                {
                    st.send_to.push_back(peer);
                }
                else if (this_site == peer)
                {
                    st.recv_from.push_back(owner);
                    st.combine = combine_kind::take;
                }

                bool const in_upper = this_site >= mid;
                if (in_upper != (owner >= mid))
                {
                    owner = peer;
                }
                (in_upper ? first : last) = mid;
            }
            p.rounds.push_back(HPX_MOVE(st));
        }

        return p;
    }

    program star_gather(
        std::uint32_t num_sites, std::uint32_t this_site, std::uint32_t root)
    {
        validate_site(num_sites, this_site, "engine::star_gather");
        validate_root(num_sites, root, "engine::star_gather");

        program p{num_sites, this_site, root, {}};
        if (num_sites <= 1)
        {
            return p;
        }

        step st{};
        if (this_site == root)
        {
            for (std::uint32_t s = 0; s < num_sites; ++s)
            {
                if (s != root)
                {
                    st.recv_from.push_back(s);
                }
            }
            st.combine = combine_kind::place;
        }
        else
        {
            st.send_to.push_back(root);
        }
        p.rounds.push_back(HPX_MOVE(st));
        return p;
    }

    program star_scatter(
        std::uint32_t num_sites, std::uint32_t this_site, std::uint32_t root)
    {
        validate_site(num_sites, this_site, "engine::star_scatter");
        validate_root(num_sites, root, "engine::star_scatter");

        program p{num_sites, this_site, root, {}};
        if (num_sites <= 1)
        {
            return p;
        }

        step st{};
        if (this_site == root)
        {
            for (std::uint32_t s = 0; s < num_sites; ++s)
            {
                if (s != root)
                {
                    st.send_to.push_back(s);
                }
            }
            st.scatter_slice = true;
        }
        else
        {
            st.recv_from.push_back(root);
            st.combine = combine_kind::take;
        }
        p.rounds.push_back(HPX_MOVE(st));
        return p;
    }

    program all_pairs(
        std::uint32_t num_sites, std::uint32_t this_site, bool scatter_slice)
    {
        validate_site(num_sites, this_site, "engine::all_pairs");

        program p{num_sites, this_site, 0, {}};
        if (num_sites <= 1)
        {
            return p;
        }

        step st{};
        for (std::uint32_t s = 0; s < num_sites; ++s)
        {
            if (s != this_site)
            {
                st.send_to.push_back(s);
                st.recv_from.push_back(s);
            }
        }
        st.combine = combine_kind::place;
        st.scatter_slice = scatter_slice;
        p.rounds.push_back(HPX_MOVE(st));
        return p;
    }

    program kogge_stone_inclusive_scan(
        std::uint32_t num_sites, std::uint32_t this_site)
    {
        validate_site(
            num_sites, this_site, "engine::kogge_stone_inclusive_scan");

        program p{num_sites, this_site, 0, {}};
        if (num_sites <= 1)
        {
            return p;
        }

        std::uint32_t stride = 1;
        while (stride < num_sites)
        {
            step st{};
            if (this_site < num_sites - stride)
            {
                st.send_to.push_back(this_site + stride);
            }
            if (this_site >= stride)
            {
                st.recv_from.push_back(this_site - stride);
                st.combine = combine_kind::ordered_left;
            }
            p.rounds.push_back(HPX_MOVE(st));

            if (stride > (num_sites - 1) / 2)
            {
                break;
            }
            stride <<= 1U;
        }

        return p;
    }

    program kogge_stone_exclusive_scan(
        std::uint32_t num_sites, std::uint32_t this_site)
    {
        validate_site(
            num_sites, this_site, "engine::kogge_stone_exclusive_scan");

        program p{num_sites, this_site, 0, {}};
        if (num_sites <= 1)
        {
            return p;
        }

        // Round 0 shifts each local value one site to the right.
        step shift{};
        if (this_site < num_sites - 1)
        {
            shift.send_to.push_back(this_site + 1);
        }
        if (this_site > 0)
        {
            shift.recv_from.push_back(this_site - 1);
            shift.combine = combine_kind::take;
        }
        p.rounds.push_back(HPX_MOVE(shift));

        // Remaining rounds scan the active sites 1 through num_sites - 1.
        std::uint32_t const active_n = num_sites - 1;
        std::uint32_t stride = 1;
        while (stride < active_n)
        {
            step st{};
            if (this_site > 0)
            {
                if (this_site < num_sites - stride)
                {
                    st.send_to.push_back(this_site + stride);
                }
                if (this_site > stride)
                {
                    st.recv_from.push_back(this_site - stride);
                    st.combine = combine_kind::ordered_left;
                }
            }
            p.rounds.push_back(HPX_MOVE(st));

            if (stride > (active_n - 1) / 2)
            {
                break;
            }
            stride <<= 1U;
        }

        return p;
    }

    program dissemination_barrier(
        std::uint32_t num_sites, std::uint32_t this_site)
    {
        validate_site(num_sites, this_site, "engine::dissemination_barrier");

        program p{num_sites, this_site, 0, {}};
        if (num_sites <= 1)
        {
            return p;
        }

        std::uint32_t stride = 1;
        while (stride < num_sites)
        {
            step st{};
            st.send_to.push_back(static_cast<std::uint32_t>(
                (std::uint64_t(this_site) + stride) % num_sites));
            st.recv_from.push_back(static_cast<std::uint32_t>(
                (std::uint64_t(this_site) + num_sites - stride) % num_sites));
            p.rounds.push_back(HPX_MOVE(st));

            if (stride > (num_sites - 1) / 2)
            {
                break;
            }
            stride <<= 1U;
        }

        return p;
    }
}    // namespace hpx::collectives::detail::engine

#endif    // !HPX_COMPUTE_DEVICE_CODE
