//  Copyright (c) 2007-2021 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/naming_base/address.hpp>

#include <cstddef>
#include <cstdint>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::naming {

    template <typename Archive>
    void address::save(Archive& ar, unsigned int /* version */) const
    {
        std::size_t const address = reinterpret_cast<std::size_t>(address_);
        serialization::detail::serialize_as_block(
            ar, locality_.get_msb(), locality_.get_lsb(), type_, address);
    }

    template <typename Archive>
    void address::load(Archive& ar, unsigned int /* version */)
    {
        std::uint64_t msb = 0;
        std::uint64_t lsb = 0;
        std::size_t address = 0;
        serialization::detail::serialize_as_block(ar, msb, lsb, type_, address);

        // strip lock-bit upon receive (as gid_type's load does)
        locality_.set_msb(msb & ~gid_type::is_locked_mask);
        locality_.set_lsb(lsb);
        address_ = reinterpret_cast<address_type>(address);
    }

    template HPX_EXPORT void address::save(
        serialization::output_archive&, unsigned int) const;

    template HPX_EXPORT void address::load(
        serialization::input_archive&, unsigned int);
}    // namespace hpx::naming
