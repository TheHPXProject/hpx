//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/type_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::serialization::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Records where in the serialized data an output archive has written the
    // ids (managed and unmanaged). It is used only if it was added to the
    // archive before saving; the serialization of an id_type adds to it.
    //
    // A position is the offset of a gid from the start of the data. The gid
    // includes the credits a managed id owns. Whoever keeps the data (e.g. a
    // component storage) can find the objects it refers to this way, or
    // replace the ids, without knowing the serialized type. Use
    // read_saved_gid and replace_saved_gid for this, they know how a gid is
    // written.
    //
    // The archive must write everything into one buffer: with zero-copy chunks
    // or a filter (compression) the positions don't refer to that buffer. It
    // must use type checking, the native byte order and array optimization,
    // as archives do by default.
    HPX_CXX_EXPORT class saved_gid_types
    {
    public:
        saved_gid_types() = default;

        // Called right after a gid was written, with the size of the data
        // written so far.
        HPX_EXPORT void add(std::size_t size);

        // The recorded positions, in ascending order
        [[nodiscard]] std::vector<std::uint64_t> move_positions() noexcept
        {
            return std::exchange(positions_, {});
        }

        void reset() noexcept
        {
            positions_.clear();
        }

    private:
        std::vector<std::uint64_t> positions_;
    };

    // Returns the gid that was written at the given position.
    HPX_CXX_EXPORT HPX_EXPORT naming::gid_type read_saved_gid(
        std::span<char const> data, std::uint64_t position);

    // Replaces the gid that was written at the given position. The credits of
    // the old one are not given back, and the new one must own the credits it
    // holds.
    HPX_CXX_EXPORT HPX_EXPORT void replace_saved_gid(std::span<char> data,
        std::uint64_t position, naming::gid_type const& gid);
}    // namespace hpx::serialization::detail

namespace hpx::util {

    // This is explicitly instantiated to ensure that the id is stable across
    // shared libraries.
    template <>
    struct extra_data_helper<hpx::serialization::detail::saved_gid_types>
    {
        HPX_EXPORT static extra_data_id_type id() noexcept;
        static void reset(serialization::detail::saved_gid_types* data) noexcept
        {
            data->reset();
        }
    };
}    // namespace hpx::util
