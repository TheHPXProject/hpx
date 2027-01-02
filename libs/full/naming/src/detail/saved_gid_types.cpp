//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/naming/detail/saved_gid_types.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace hpx::serialization::detail {

    namespace {

        // A gid is written as one block of its most and its least
        // significant half (see save(output_archive&, gid_type const&,
        // unsigned) and serialize_as_block), after a marker for its type. A
        // position is the one of the first half, i.e. after the marker.
        constexpr std::size_t half_size = sizeof(std::uint64_t);
        constexpr std::size_t lsb_offset = half_size;
        constexpr std::size_t saved_gid_size = lsb_offset + half_size;

        // Checks that there may be a gid at the given position: the data may
        // come from elsewhere, e.g. from a checkpoint.
        void check_position(
            std::span<char const> data, std::uint64_t const position)
        {
            if (data.size() < saved_gid_size + sizeof(fundamental_types) ||
                position < sizeof(fundamental_types) ||
                position > data.size() - saved_gid_size ||
                static_cast<fundamental_types>(
                    data[position - sizeof(fundamental_types)]) !=
                    array_of_fundamental_type_v<std::byte>)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "serialization::detail::check_position",
                    "there is no global id at position {} of the data (size: "
                    "{})",
                    position, data.size());
            }
        }
    }    // namespace

    void saved_gid_types::add(std::size_t const size)
    {
        HPX_ASSERT(size >= saved_gid_size);
        positions_.push_back(size - saved_gid_size);
    }

    naming::gid_type read_saved_gid(
        std::span<char const> data, std::uint64_t const position)
    {
        check_position(data, position);

        // the halves are not aligned in the data
        std::uint64_t msb = 0;
        std::uint64_t lsb = 0;
        std::memcpy(&msb, data.data() + position, half_size);
        std::memcpy(&lsb, data.data() + position + lsb_offset, half_size);
        return naming::gid_type(msb, lsb);
    }

    void replace_saved_gid(std::span<char> data, std::uint64_t const position,
        naming::gid_type const& gid)
    {
        check_position(data, position);

        // the copy doesn't have the lock-bit, which must not be saved
        naming::gid_type const unlocked = gid;
        std::uint64_t const msb = unlocked.get_msb();
        std::uint64_t const lsb = unlocked.get_lsb();
        std::memcpy(data.data() + position, &msb, half_size);
        std::memcpy(data.data() + position + lsb_offset, &lsb, half_size);
    }
}    // namespace hpx::serialization::detail

namespace hpx::util {

    // This is explicitly instantiated to ensure that the id is stable across
    // shared libraries.
    extra_data_id_type
    extra_data_helper<serialization::detail::saved_gid_types>::id() noexcept
    {
        static extra_data_id_type const id =
            hpx::util::detail::next_extra_data_id();
        return id;
    }
}    // namespace hpx::util
