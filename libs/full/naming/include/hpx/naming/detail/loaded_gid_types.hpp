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
#include <utility>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::serialization::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Records the gids (with their credits) of the managed ids that an input
    // archive has loaded. It is used only if it was added to the archive
    // before loading; the de-serialization of an id_type adds to it.
    //
    // A loaded managed id owns the credit that was written with it, and gives
    // it back when it goes away. Whoever provided the credits for the data
    // (e.g. a component storage that renews the credits of its data before
    // re-creating a component from it) can tell from this list which of them
    // are owned by loaded ids, also if the de-serialization failed halfway,
    // and give back the others.
    HPX_CXX_EXPORT class loaded_gid_types
    {
    public:
        loaded_gid_types() = default;

        // Called before the id takes over the credit of 'gid': if recording
        // fails, the id doesn't own it either.
        void add(naming::gid_type const& gid)
        {
            gids_.push_back(gid);
        }

        [[nodiscard]] std::vector<naming::gid_type> const& gids() const noexcept
        {
            return gids_;
        }

        void reset() noexcept
        {
            gids_.clear();
        }

    private:
        std::vector<naming::gid_type> gids_;
    };
}    // namespace hpx::serialization::detail

namespace hpx::util {

    // This is explicitly instantiated to ensure that the id is stable across
    // shared libraries.
    template <>
    struct extra_data_helper<hpx::serialization::detail::loaded_gid_types>
    {
        HPX_EXPORT static extra_data_id_type id() noexcept;
        static void reset(
            serialization::detail::loaded_gid_types* data) noexcept
        {
            data->reset();
        }
    };
}    // namespace hpx::util
