//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>

namespace hpx::serialization::detail {

    // The chunks that the preprocessing pass finds would be sent zero-copy.
    // The preprocessing archive has no chunk list: it counts the data of
    // these chunks as written into the archive, as the archive's size
    // (preprocess_container) has to include them. They are recorded here
    // as well, so that the size of the archive's own buffer is known too
    // (the size less the bytes of these chunks). Created only if there is
    // such a chunk.
    HPX_CXX_CORE_EXPORT struct preprocess_zero_copy_chunks
    {
        // the bytes of the chunks' data
        std::size_t bytes = 0;

        // the number of chunks
        std::size_t count = 0;
    };
}    // namespace hpx::serialization::detail

// This is explicitly instantiated to ensure that the id is stable across shared
// libraries.
template <>
struct hpx::util::extra_data_helper<
    hpx::serialization::detail::preprocess_zero_copy_chunks>
{
    HPX_CORE_EXPORT static extra_data_id_type id() noexcept;

    // the archive is reset for each pass
    static constexpr void reset(
        serialization::detail::preprocess_zero_copy_chunks* chunks) noexcept
    {
        *chunks = {};
    }
};
